// Host-side NVN interface (the reference approach: take over nvnBootstrapLoader,
// so the sdk's NVN driver — which would load the system nvn module — never runs).
//
// Every proc name the game asks for gets a guest-callable entry address in a
// reserved range; the dispatcher routes those addresses here. Builder and object
// state the game can observe is kept host-side keyed by the caller's opaque
// pointers (all such access goes through this interface). Unimplemented calls are
// logged once with their name and arguments and return 0, so the next missing
// piece is always visible.
#include "cpu.h"
#include "sha256.h"
#include "nvn_view.h"
#include "nvn_layout.h"

#define NVN_ENTRY_BASE   0x0F000000ull
#define NVN_ENTRY_STRIDE 0x10ull
#define NVN_MAX_PROCS    2048
#define NVN_MAX_OBJS     65536
#define NVN_OBJ_HASH     (1u << 17)   /* open addressing, load factor <= 0.5 */
#define NVN_CMD_HANDLE_BASE 0x0F800000ull

typedef struct {
  char name[72];
  uint8_t kind;
  uint8_t logged;
  unsigned calls;
} NvnProc;

enum {
  K_GENERIC = 0,   /* log once, return 0 */
  K_VOID,          /* no-op, return 0 */
  K_TRUE,          /* return NVN_TRUE (1) */
  K_PROC_ADDR,
  K_DEVICE_INT,
  K_WINDOW_ACQ,
  K_QUEUE_ACQ,
  K_SYNC_WAIT,
  K_GET_VALUE,
  K_FENCE_SYNC,
};

enum {
  O_MPB = 1, O_MEMPOOL, O_BUFFB, O_BUFFER, O_TEXB, O_TEXTURE,
  O_SAMPLERB, O_SAMPLER, O_PROGRAM, O_WINB, O_WINDOW, O_QUEB, O_QUEUE,
  O_CMDBUF, O_SYNC, O_EVENT, O_EVENTB,
};

typedef struct {
  uint64_t key;
  int kind;
  uint64_t a, b, c, d;
  uint64_t e;                  /* swizzle (low 32) | stride (high 32) */
  int32_t i0, i1, i2, i3;      /* w, h, d, levels */
  int32_t i4, i5, i6, i7;      /* texture: target, samples, flags, pkg_block_h+1 */
} NvnObj;

static NvnProc g_proc[NVN_MAX_PROCS];
static unsigned g_proc_count;
static NvnObj g_obj[NVN_MAX_OBJS];
static unsigned g_obj_count;
/* Guest threads create buffers/textures on loader threads while the main
   thread keeps submitting, so the append-only object table is shared state:
   an unlocked pair of inserts can lose an entry, which then makes a later
   Initialize copy from a builder that "is not there". */
static volatile int g_obj_lock;
static inline void obj_lock(void) {
  while (__atomic_exchange_n(&g_obj_lock, 1, __ATOMIC_ACQUIRE)) {}
}
static inline void obj_unlock(void) { __atomic_store_n(&g_obj_lock, 0, __ATOMIC_RELEASE); }
/* nvn_obj is on every NVN entry, and the guest creates thousands of buffers,
   textures, samplers and programs; a linear scan over the whole table turned
   into the bottleneck (and, at 2048 entries, silently failed to register new
   objects — later pools then reported address 0). */
static uint32_t g_obj_hash[NVN_OBJ_HASH];   /* object index + 1, 0 = empty */

/* Texture pool registrations: the guest registers a texture under a small id
   and later only passes id|sampler<<20 through the command buffer, so the
   id->texture mapping must be kept on the host. The descriptor is snapshotted
   here, at registration time: the guest reuses NVNtexture memory for later
   objects, so resolving an id lazily at replay time can hit a dead object. */
#define NVN_TEX_MAX 65536
typedef struct {
  uint64_t tex;              /* NVNtexture* registered at this id */
  uint32_t fmt, tgt, w, h, d, levels, samples, flags, stride, pkg, swz;
  uint64_t pool, off;
  uint8_t has_state;
  uint32_t v_base_level, v_levels, v_min_layer, v_layers;
  uint32_t v_format, v_target, v_swizzle;   /* 0xffffffff = not set */
} NvnTexReg;
static NvnTexReg g_tex_reg[NVN_TEX_MAX];
/* Registration history ring: guest threads' stderr is not proxied, so the
   worker reads this ring to see what an id was registered with over time. */
typedef struct {
  uint32_t seq, id, has, fmt, w, h, tgt, levels;
  uint64_t tex, pool;
  uint64_t off, storage;
  uint32_t view_fmt, view_tgt, spare[2];
} NvnTexLog;
#define NVN_TEX_LOG 4096
static NvnTexLog g_tex_log[NVN_TEX_LOG];
static uint32_t g_tex_log_seq;
/* Small ids (the ones boot-time UI binds) are registered rarely, long before
   the generic ring's window, so they get their own full-history ring. */
static NvnTexLog g_tex_small[NVN_TEX_LOG];
static uint32_t g_tex_small_seq;
/* Initialize history (the same guest threads' stderr is not proxied). */
typedef struct {
  uint32_t seq, status, fmt, w, h, d, tgt, lv;
  uint32_t pool, pool_hi, off, off_hi;
  uint32_t tex, tex_hi, builder, builder_hi;
} NvnInitLog;
#define NVN_INIT_LOG (1u << 18)   /* full boot history for the swapchain textures */
static NvnInitLog g_init_log[NVN_INIT_LOG];
static uint32_t g_init_log_seq;
static uint32_t g_tex_desc[24];
static uint32_t g_tex_regs, g_tex_binds, g_tex_bind_nz;
static uint32_t g_tex_init_ok, g_tex_init_missing, g_tex_init_nodims;
static uint32_t g_tex_small_logged;
static uint32_t g_tex_storage_logged;
static uint32_t tex_snap_intern(uint32_t id);        /* defined with the exports */
static uint32_t tex_snap_intern_ptr(uint64_t tp);    /* texture object pointer */
static uint32_t tex_snap_intern_view(Ctx *c, uint64_t tp, uint64_t view);
static int tex_snap_read(uint32_t serial, uint32_t *words);
static int tex_snap_read_locked(uint32_t serial, uint32_t *words);
static int tex_guest_addr(uint64_t guest, size_t n, uint64_t *out);

/* Sampler pool state. Combined texture handles carry the sampler id in bits
   20..31, and separate sampler handles are id<<20, so a draw only ever names
   an id here. Samplers are also registered per pool slot, exactly like
   textures. */
#define NVN_SMP_MAX 4096
typedef struct {
  uint32_t minf, magf, ws, wt, wr, cmp_mode, cmp_func, reduction;
  float lod_min, lod_max, lod_bias, aniso;
} NvnSmpPar;
static NvnSmpPar g_smp_reg[NVN_SMP_MAX];
static uint32_t g_smp_valid[NVN_SMP_MAX / 32];
static uint32_t g_smp_desc[16];
static uint32_t g_smp_regs;

/* nvnTextureWriteTexels: the guest uploads texel data straight to GPU memory,
   so nothing lands in the arena. Record each write for the replay, which
   applies it to the WebGPU texture with writeTexture (source rows are linear). */
typedef struct {
  uint32_t seq, tex, level, layer, flags;
  int32_t x, y, z, w, h, d;
  uint32_t snapshot; /* former padding; v2 freezes the write-time descriptor */
  uint64_t src;
  int64_t row, img;
} NvnWriteTexels;
_Static_assert(sizeof(NvnWriteTexels) == 72 && offsetof(NvnWriteTexels, snapshot) == 44,
               "texture write ring ABI");
#define NVN_WRITE_LOG 4096
static NvnWriteTexels g_tex_writes[NVN_WRITE_LOG];
static uint32_t g_tex_write_seq;

/* nvnCommandBufferCopyTextureToTexture: a GPU-side copy between textures. */
typedef struct {
  uint32_t seq, src, dst, flags;
  int32_t sx, sy, sz, sw, sh, sd;
  int32_t dx, dy, dz;
} NvnCopyTex;
static NvnCopyTex g_tex_copies[NVN_WRITE_LOG];
static uint32_t g_tex_copy_seq;

static void tex_write_record(Ctx *c, uint64_t tex, uint64_t view, uint64_t region,
                             uint64_t src, int64_t row, int64_t img, uint32_t strided) {
  uint32_t li = __atomic_fetch_add(&g_tex_write_seq, 1, __ATOMIC_RELAXED);
  NvnWriteTexels *W = &g_tex_writes[li % NVN_WRITE_LOG];
  __atomic_store_n(&W->seq, 0, __ATOMIC_RELEASE);
  W->tex = (uint32_t)tex; W->level = 0; W->layer = 0;
  W->snapshot = tex_snap_intern_view(c, tex, view);
  W->flags = strided; W->x = W->y = W->z = 0; W->w = W->h = W->d = 0;
  W->src = src; W->row = row; W->img = img;
  if (region) {
    uint64_t p = nx_g2p(region, 24, c->pc);
    if (p + 24 <= nx_mem_size) {
      int32_t r[6];
      memcpy(r, nx_mem + p, sizeof r);
      W->x = r[0]; W->y = r[1]; W->z = r[2];
      W->w = r[3]; W->h = r[4]; W->d = r[5];
    }
  }
  uint32_t words[24];
  if (tex_snap_read(W->snapshot, words)) {
    W->level = words[15]; W->layer = words[17];
  }
  /* The reservation count may already be visible to the replay worker. */
  __atomic_store_n(&W->seq, li + 1, __ATOMIC_RELEASE);
}

static void smp_defaults(NvnSmpPar *p) {
  p->minf = 4; p->magf = 1;
  p->ws = p->wt = p->wr = 1;          /* NVN_WRAP_MODE_REPEAT */
  p->cmp_mode = 0; p->cmp_func = 2;   /* no compare, LESS */
  p->reduction = 0;
  p->lod_min = -1000.f; p->lod_max = 1000.f; p->lod_bias = 0.f; p->aniso = 1.f;
}
/* NVN sampler objects are opaque, but the game copies them by value. Keep
   parameters in guest-owned storage rather than a table keyed by its address.
   The compact payload fits both 96-byte builders and 48-byte samplers. */
typedef struct {
  uint8_t minf, magf, ws, wt, wr, cmp_mode, cmp_func, reduction;
  float lod_min, lod_max, lod_bias, aniso, border[4];
} NvnSmpData;
typedef struct { uint64_t device; NvnSmpData p; } NvnSmpBuilderGuest;
typedef struct { uint32_t magic; NvnSmpData p; } NvnSamplerGuest;
_Static_assert(sizeof(NvnSmpBuilderGuest) == 48 && sizeof(NvnSamplerGuest) == 44,
               "sampler data must fit opaque guest objects");
#define NVN_SAMPLER_MAGIC 0x00504d53u
static NvnSmpData *smp_guest(Ctx *c, uint64_t address, int builder) {
  uint64_t offset = builder ? 8 : 4;
  return (NvnSmpData *)(nx_mem + nx_g2p(address + offset, sizeof(NvnSmpData), c->pc));
}
static void smp_unpack(const NvnSmpData *s, NvnSmpPar *p) {
  p->minf=s->minf; p->magf=s->magf; p->ws=s->ws; p->wt=s->wt; p->wr=s->wr;
  p->cmp_mode=s->cmp_mode; p->cmp_func=s->cmp_func; p->reduction=s->reduction;
  p->lod_min=s->lod_min; p->lod_max=s->lod_max; p->lod_bias=s->lod_bias; p->aniso=s->aniso;
}
static int nvn_sampler_specific(Ctx *c, const char *name) {
  uint64_t object=c->x[0], a1=c->x[1], a2=c->x[2], a3=c->x[3];
  if (!strcmp(name,"nvnSamplerPoolInitialize")) { c->x[0]=1; return 1; }
  if (!strcmp(name,"nvnSamplerPoolRegisterSampler") || !strcmp(name,"nvnSamplerPoolRegisterSamplerBuilder")) {
    if (a1 < NVN_SMP_MAX) {
      NvnSmpData data=*smp_guest(c,a2,strstr(name,"Builder")!=NULL);
      NvnSmpPar parameters; smp_unpack(&data,&parameters);
      obj_lock(); g_smp_reg[a1]=parameters;
      g_smp_valid[a1>>5] |= 1u << (a1&31); g_smp_regs++; obj_unlock();
    }
    c->x[0]=0; return 1;
  }
  if (!strcmp(name,"nvnSamplerInitialize")) {
    NvnSmpData data=*smp_guest(c,a1,1);
    NvnSamplerGuest *sampler=(NvnSamplerGuest *)(nx_mem+nx_g2p(object,sizeof *sampler,c->pc));
    sampler->magic=NVN_SAMPLER_MAGIC; sampler->p=data; c->x[0]=1; return 1;
  }
  if (!strcmp(name,"nvnSamplerFinalize")) { nx_st32(c,object,0);c->x[0]=0;return 1; }
  if (!strcmp(name,"nvnSamplerCompare")) {
    const NvnSmpData *x=smp_guest(c,object,0), *y=smp_guest(c,a1,0);
    c->x[0]=!memcmp(x,y,8) && x->lod_min==y->lod_min && x->lod_max==y->lod_max &&
      x->lod_bias==y->lod_bias && x->aniso==y->aniso && !memcmp(x->border,y->border,16);
    return 1;
  }
  int builder=!strncmp(name,"nvnSamplerBuilder",17);
  if (!builder && strncmp(name,"nvnSampler",10)) return 0;
  const char *operation=name+(builder?17:10);
  if (strcmp(operation,"SetDefaults") && strcmp(operation,"SetDevice") &&
      strncmp(operation,"Set",3) && strncmp(operation,"Get",3)) return 0;
  if (builder && !strcmp(operation,"SetDevice")) { nx_st64(c,object,a1);c->x[0]=0;return 1; }
  if (builder && !strcmp(operation,"GetDevice")) { c->x[0]=nx_ld64(c,object);return 1; }
  NvnSmpData *p=smp_guest(c,object,builder);
  if (!strcmp(operation,"SetDefaults")) {
    memset(p,0,sizeof *p);p->minf=4;p->magf=1;p->ws=p->wt=p->wr=1;p->cmp_func=2;
    p->lod_min=-1000.f;p->lod_max=1000.f;p->aniso=1.f;
  } else if (!strcmp(operation,"SetMinMagFilter")) { p->minf=(uint8_t)a1;p->magf=(uint8_t)a2;
  } else if (!strcmp(operation,"SetMinFilter")) { p->minf=(uint8_t)a1;
  } else if (!strcmp(operation,"SetMagFilter")) { p->magf=(uint8_t)a1;
  } else if (!strcmp(operation,"SetWrapMode")) { p->ws=(uint8_t)a1;p->wt=(uint8_t)a2;p->wr=(uint8_t)a3;
  } else if (!strcmp(operation,"SetCompare")) { p->cmp_mode=(uint8_t)a1;p->cmp_func=(uint8_t)a2;
  } else if (!strcmp(operation,"SetReductionFilter")) { p->reduction=(uint8_t)a1;
  } else if (!strcmp(operation,"SetLodClamp")) { p->lod_min=c->v[0].fs[0];p->lod_max=c->v[1].fs[0];
  } else if (!strcmp(operation,"SetLodBias")) { p->lod_bias=c->v[0].fs[0];
  } else if (!strcmp(operation,"SetMaxAnisotropy")) { p->aniso=c->v[0].fs[0];
  } else if (!strcmp(operation,"SetLodSnap")) { /* Backend has no LOD-snap equivalent. */
  } else if (!strcmp(operation,"SetBorderColor") || !strcmp(operation,"SetBorderColori") || !strcmp(operation,"SetBorderColorui")) {
    uint64_t source=nx_g2p(a1,16,c->pc);
    for (unsigned i=0;i<4;i++) {
      if (!strcmp(operation,"SetBorderColor")) memcpy(p->border+i,nx_mem+source+i*4,4);
      else if (!strcmp(operation,"SetBorderColori")) { int32_t v;memcpy(&v,nx_mem+source+i*4,4);p->border[i]=(float)v; }
      else { uint32_t v;memcpy(&v,nx_mem+source+i*4,4);p->border[i]=(float)v; }
    }
  } else if (!strcmp(operation,"GetMinMagFilter")) { nx_st32(c,a1,p->minf);nx_st32(c,a2,p->magf);
  } else if (!strcmp(operation,"GetWrapMode")) { nx_st32(c,a1,p->ws);nx_st32(c,a2,p->wt);nx_st32(c,a3,p->wr);
  } else if (!strcmp(operation,"GetLodClamp")) {
    uint32_t lo,hi;memcpy(&lo,&p->lod_min,4);memcpy(&hi,&p->lod_max,4);nx_st32(c,a1,lo);nx_st32(c,a2,hi);
  } else if (!strcmp(operation,"GetCompare")) { nx_st32(c,a1,p->cmp_mode);nx_st32(c,a2,p->cmp_func);
  } else if (!strcmp(operation,"GetLodBias") || !strcmp(operation,"GetMaxAnisotropy") || !strcmp(operation,"GetLodSnap")) {
    c->v[0].fs[0]=!strcmp(operation,"GetLodBias")?p->lod_bias:!strcmp(operation,"GetMaxAnisotropy")?p->aniso:0;
  } else if (!strcmp(operation,"GetReductionFilter")) { c->x[0]=p->reduction;return 1;
  } else if (!strcmp(operation,"GetBorderColor") || !strcmp(operation,"GetBorderColori") || !strcmp(operation,"GetBorderColorui")) {
    for (unsigned i=0;i<4;i++) {
      uint32_t value;
      if (!strcmp(operation,"GetBorderColor")) memcpy(&value,p->border+i,4);
      else if (!strcmp(operation,"GetBorderColori")) value=(uint32_t)(int32_t)p->border[i];
      else value=(uint32_t)p->border[i];
      nx_st32(c,a1+i*4,value);
    }
  } else return 0;
  c->x[0]=0;return 1;
}
static NvnObj *nvn_obj(uint64_t key, int kind, int create);
static inline uint32_t obj_hash(uint64_t key, int kind) {
  uint64_t h = key * 0x9E3779B97F4A7C15ull + (uint64_t)kind * 0xC2B2AE3D27D4EB4Full;
  h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
  return (uint32_t)h & (NVN_OBJ_HASH - 1);
}
static uint64_t g_cmd_serial;
static struct { uint64_t handle, cb; } g_cmd_map[65536];
static unsigned g_cmd_map_n;
static int64_t g_sampling;
/* C1: raw NVN call trace. Every bootstrap entry records its procedure index and
   the six argument registers; the host joins the procedure names from g_proc and
   slices a frame at each present. This is the authoritative description of the
   guest's command stream the WebGPU replay must reproduce. */
#define NVN_TRACE_SLOTS 32768
typedef struct {
  uint32_t seq;        /* published last (release store) */
  uint32_t proc;       /* index into g_proc */
  uint64_t x[6];       /* x0..x5 as the guest passed them */
} NvnTrace;
static NvnTrace g_trace[NVN_TRACE_SLOTS];
static volatile uint32_t g_trace_count;
static uint32_t g_trace_seq;
static void nvn_trace_push(unsigned proc, const uint64_t *x) {
  unsigned slot = __atomic_fetch_add(&g_trace_count, 1, __ATOMIC_RELAXED);
  NvnTrace *e = &g_trace[slot % NVN_TRACE_SLOTS];
  e->proc = proc;
  memcpy(e->x, x, sizeof e->x);
  __atomic_store_n(&e->seq, __atomic_add_fetch(&g_trace_seq, 1, __ATOMIC_RELAXED),
                   __ATOMIC_RELEASE);
}
/* Counters the host presents in its HUD and uses to detect a frame loop that
   never presents. */
static uint64_t g_draw_calls, g_presents, g_cmd_calls, g_clear_calls;
/* The guest builds vertex state arrays on its stack and reuses that memory, so
   the arrays must be copied out at bind time (the reference driver does the
   same). These are the raw NVNvertexAttribState (4 B) / stream state (8 B). */
static uint32_t g_va_n;
static uint64_t g_vs_n;

/* Inline updates belong to command order, while replay consumes draws later.
   Immutable page-shared images retain earlier versions without copying 64 KiB
   for every small update. All image references are protected by obj_lock. */
#define NVN_INLINE_BYTES 65536
#define NVN_INLINE_PAGE 256
#define NVN_INLINE_PAGES (NVN_INLINE_BYTES / NVN_INLINE_PAGE)
typedef struct { unsigned refs; uint8_t data[NVN_INLINE_PAGE]; } NvnUbPage;
typedef struct {
  unsigned refs;
  uint32_t serial, size;
  NvnUbPage *pages[NVN_INLINE_PAGES];
} NvnUbImage;
typedef struct NvnUbBinding {
  uint64_t address;
  NvnUbImage *image;
  struct NvnUbBinding *next;
} NvnUbBinding;
static uint32_t g_inline_serial, g_inline_failures;
static void *inline_alloc(size_t n) {
  void *p = calloc(1, n);
  if (!p) { fprintf(stderr, "[nvn] inline uniform allocation failed\n"); abort(); }
  return p;
}
static void inline_release(NvnUbImage *image) {
  if (!image || --image->refs) return;
  unsigned count = (image->size + NVN_INLINE_PAGE - 1) / NVN_INLINE_PAGE;
  for (unsigned i = 0; i < count; i++)
    if (!--image->pages[i]->refs) free(image->pages[i]);
  free(image);
}

/* ---------- C1: draw capture ----------
   Every command buffer gets its own bound state, because the guest records
   several buffers on different threads within one frame. A draw snapshots the
   state of the buffer it is recorded on into a ring the worker replays in
   WebGPU. Guest addresses in the packets index the arena at
   nx_nvn_mem_addr() + addr. */
#define NVN_CB_BUCKETS 1024
#define NVN_STAGES 6
/* The translator maps Maxwell c3..c16 to NVN user slots 0..13.
   Retain the first four in the original packet prefix for old workers. */
#define NVN_UB_PREFIX 4
#define NVN_UB_PER_STAGE 14
#define NVN_UB_EXTRA (NVN_UB_PER_STAGE - NVN_UB_PREFIX)
#define NVN_ATTRS 16
#define NVN_STREAMS 16
/* Combined texture handles occupy c2[0x20..0x120) in eight-byte
   increments. The separate texture table uses different bindings. */
#define NVN_TEX_PREFIX 16
#define NVN_TEX_PER_STAGE 32
#define NVN_TEX_EXTRA (NVN_TEX_PER_STAGE - NVN_TEX_PREFIX)
#define NVN_SBUF_PER_STAGE 16
#define NVN_IMG_PER_STAGE 16
#define NVN_RT_COLOR 8
typedef struct NvnCbState {
  uint64_t cb;
  uint64_t prog;
  uint32_t nva, nvs, nvb;
  uint32_t va[NVN_ATTRS];
  uint64_t vs[NVN_STREAMS];
  uint64_t vb_addr[NVN_STREAMS], vb_size[NVN_STREAMS];
  uint64_t ub_addr[NVN_STAGES][NVN_UB_PER_STAGE];
  uint64_t ub_size[NVN_STAGES][NVN_UB_PER_STAGE];
  uint64_t tex[NVN_STAGES][NVN_TEX_PER_STAGE];
  uint32_t texsnap[NVN_STAGES][NVN_TEX_PER_STAGE];   /* descriptor at bind time */
  uint32_t rtsnap[NVN_RT_COLOR], depthsnap;
  uint32_t frame;                                    /* last present seen */
  uint64_t color[NVN_RT_COLOR], depth;
  uint32_t ncolor;
  float vp[4], dr[2];
  int32_t sc[4];
  /* Bound through nvnCommandBufferBindColorState/BindBlendState; the guest
     enables standard SRC_ALPHA/ONE_MINUS_SRC_ALPHA blending for the UI/title
     passes, which the replay must reproduce per target. */
  uint32_t color_state;
  uint64_t blend_states[8];   /* NVNblendState per MRT target (word & 7) */
  /* A bound but disabled test differs from a legacy packet with no state. */
  uint32_t depth_state;
  /* TEMP DEBUG: commands recorded right after binding the composite target. */
  uint32_t watch44;
  uint64_t blend_state;
  NvnUbBinding *inline_uniforms;
  /* Compute stage bindings captured for dispatch packets. */
  uint64_t sbuf_addr[NVN_SBUF_PER_STAGE], sbuf_size[NVN_SBUF_PER_STAGE];
  uint64_t img[NVN_IMG_PER_STAGE];
  uint32_t imgsnap[NVN_IMG_PER_STAGE];
  struct NvnCbState *next;
} NvnCbState;
static NvnCbState *g_cbs[NVN_CB_BUCKETS];

static unsigned cb_bucket(uint64_t cb) {
  return (unsigned)((cb >> 4) ^ (cb >> 20)) & (NVN_CB_BUCKETS - 1);
}

static NvnCbState *cb_state(uint64_t cb) {
  unsigned bucket = cb_bucket(cb);
  obj_lock();
  for (NvnCbState *s = g_cbs[bucket]; s; s = s->next) {
    if (s->cb == cb) { obj_unlock(); return s; }
  }
  /* Never substitute another command buffer's bindings when the guest uses
     more objects. Each live object owns its state until Finalize. */
  NvnCbState *s = calloc(1, sizeof *s);
  if (!s) { obj_unlock(); fprintf(stderr, "[nvn] command buffer allocation failed\n"); abort(); }
  s->cb = cb;
  s->next = g_cbs[bucket];
  g_cbs[bucket] = s;
  obj_unlock();
  return s;
}

static void cb_forget(uint64_t cb) {
  obj_lock();
  NvnCbState **link = &g_cbs[cb_bucket(cb)];
  while (*link && (*link)->cb != cb) link = &(*link)->next;
  NvnCbState *s = *link;
  if (s) {
    *link = s->next;
    NvnUbBinding *binding = s->inline_uniforms;
    while (binding) {
      NvnUbBinding *next = binding->next;
      inline_release(binding->image); free(binding); binding = next;
    }
  }
  obj_unlock();
  free(s);
}

static void inline_update(NvnCbState *state, uint64_t address, uint64_t size,
                          uint64_t offset, uint64_t length, const uint8_t *bytes) {
  uint64_t base;
  if (!size || size > NVN_INLINE_BYTES || !tex_guest_addr(address, (size_t)size, &base)) {
    if (__atomic_fetch_add(&g_inline_failures, 1, __ATOMIC_RELAXED) < 8)
      fprintf(stderr, "[inline-uniform] unsupported buffer_va=%#llx bytes_u64=%llu\n",
              (unsigned long long)address, (unsigned long long)size);
    return;
  }
  obj_lock();
  NvnUbBinding *binding = state->inline_uniforms;
  while (binding && binding->address != address) binding = binding->next;
  if (!binding) {
    binding = inline_alloc(sizeof *binding); binding->address = address;
    binding->next = state->inline_uniforms; state->inline_uniforms = binding;
  }
  NvnUbImage *old = binding->image, *image = inline_alloc(sizeof *image);
  image->refs = 1; image->size = (uint32_t)size; image->serial = ++g_inline_serial;
  unsigned count = ((unsigned)size + NVN_INLINE_PAGE - 1) / NVN_INLINE_PAGE;
  for (unsigned i = 0; i < count; i++) {
    uint64_t lo = i * NVN_INLINE_PAGE, hi = lo + NVN_INLINE_PAGE;
    int touched = lo < offset + length && hi > offset;
    if (old && old->size == size && !touched) {
      image->pages[i] = old->pages[i]; image->pages[i]->refs++;
    } else {
      NvnUbPage *page = inline_alloc(sizeof *page); page->refs = 1;
      if (old && old->size == size) memcpy(page->data, old->pages[i]->data, NVN_INLINE_PAGE);
      else memcpy(page->data, nx_mem + base + lo, (size_t)(size - lo < NVN_INLINE_PAGE ? size - lo : NVN_INLINE_PAGE));
      if (touched) {
        uint64_t begin = lo > offset ? lo : offset, end = hi < offset + length ? hi : offset + length;
        memcpy(page->data + begin - lo, bytes + begin - offset, (size_t)(end - begin));
      }
      image->pages[i] = page;
    }
  }
  binding->image = image; inline_release(old); obj_unlock();
}

/* CPU writes outside an inline patch remain visible at the next draw. Refresh
   changed pages too, rather than carrying a stale baseline across recordings. */
static void inline_refresh_locked(NvnUbBinding *binding) {
  NvnUbImage *old = binding->image, *image = NULL;
  uint64_t base;
  if (!tex_guest_addr(binding->address, old->size, &base)) return;
  unsigned count = (old->size + NVN_INLINE_PAGE - 1) / NVN_INLINE_PAGE;
  for (unsigned i = 0; i < count; i++) {
    unsigned offset = i * NVN_INLINE_PAGE, bytes = old->size - offset;
    if (bytes > NVN_INLINE_PAGE) bytes = NVN_INLINE_PAGE;
    if (!memcmp(old->pages[i]->data, nx_mem + base + offset, bytes)) continue;
    if (!image) {
      image = inline_alloc(sizeof *image); *image = *old;
      image->refs = 1; image->serial = ++g_inline_serial;
      for (unsigned j = 0; j < count; j++) image->pages[j]->refs++;
    }
    NvnUbPage *page = inline_alloc(sizeof *page); page->refs = 1;
    memcpy(page->data, nx_mem + base + offset, bytes);
    if (!--image->pages[i]->refs) free(image->pages[i]);
    image->pages[i] = page;
  }
  if (image) { binding->image = image; inline_release(old); }
}

/* Uniform buffers written directly by guest CPU stores never pass through
   nvnCommandBufferUpdateUniformBuffer, so no inline image tracks them. The
   replay consumes the draw ring asynchronously after the guest may have
   reused the same buffer for a later pass, so capture an immutable page-shared
   version at draw recording time. A small direct-mapped cache reuses the last
   image for each (address,size) while its pages are unchanged. */
#define NVN_UB_SNAP_CACHE 2048
typedef struct { uint64_t address; uint32_t size; NvnUbImage *image; } NvnUbSnap;
static NvnUbSnap g_ub_snaps[NVN_UB_SNAP_CACHE];
static NvnUbImage *ub_snapshot_locked(uint64_t address, uint32_t size) {
  if (!size) return NULL;
  if (size > NVN_INLINE_BYTES) size = NVN_INLINE_BYTES;
  uint64_t base = 0;
  if (!tex_guest_addr(address, (size_t)size, &base)) return NULL;
  uint32_t h = (uint32_t)((address >> 4) ^ (address >> 16) ^ (size * 40503u));
  NvnUbSnap *e = &g_ub_snaps[h & (NVN_UB_SNAP_CACHE - 1)];
  unsigned count = (size + NVN_INLINE_PAGE - 1) / NVN_INLINE_PAGE;
  if (e->address == address && e->size == size && e->image) {
    NvnUbImage *old = e->image, *image = NULL;
    for (unsigned i = 0; i < count; i++) {
      unsigned off = i * NVN_INLINE_PAGE, bytes = size - off;
      if (bytes > NVN_INLINE_PAGE) bytes = NVN_INLINE_PAGE;
      if (!memcmp(old->pages[i]->data, nx_mem + base + off, bytes)) continue;
      if (!image) {
        image = inline_alloc(sizeof *image); *image = *old;
        image->refs = 1; image->serial = ++g_inline_serial;
        for (unsigned j = 0; j < count; j++) image->pages[j]->refs++;
      }
      NvnUbPage *page = inline_alloc(sizeof *page); page->refs = 1;
      memcpy(page->data, nx_mem + base + off, bytes);
      if (!--image->pages[i]->refs) free(image->pages[i]);
      image->pages[i] = page;
    }
    if (!image) return old;
    e->image = image;
    inline_release(old);
    return image;
  }
  if (e->image) { inline_release(e->image); e->image = NULL; }
  NvnUbImage *image = inline_alloc(sizeof *image);
  image->refs = 1; image->size = size; image->serial = ++g_inline_serial;
  for (unsigned i = 0; i < count; i++) {
    unsigned off = i * NVN_INLINE_PAGE, bytes = size - off;
    if (bytes > NVN_INLINE_PAGE) bytes = NVN_INLINE_PAGE;
    NvnUbPage *page = inline_alloc(sizeof *page); page->refs = 1;
    memcpy(page->data, nx_mem + base + off, bytes);
    image->pages[i] = page;
  }
  e->address = address; e->size = size; e->image = image;
  return image;
}

#define NVN_DRAW_SLOTS 2048
/* Low six bits match the guest descriptor built by the setters below.
   Commands share a sequence with draws so a clear needs no later draw. */
#define NVN_DEPTH_BOUND 0x100u
#define NVN_DEPTH_CLEAR 0x200u
typedef struct {
  uint32_t seq;        /* published last (release store) */
  uint32_t indexed;    /* 1 = DrawElements*, 0 = DrawArrays */
  uint32_t prim, itype, count, instances, first;
  uint64_t cb, prog, index_addr;
  uint32_t nva, nvs, nvb, ncolor;
  uint32_t va[NVN_ATTRS];
  uint64_t vs[NVN_STREAMS];
  uint64_t vb_addr[NVN_STREAMS], vb_size[NVN_STREAMS];
  uint64_t ub_addr[NVN_STAGES][NVN_UB_PREFIX];
  uint64_t ub_size[NVN_STAGES][NVN_UB_PREFIX];
  uint64_t tex[NVN_STAGES][NVN_TEX_PREFIX];
  uint64_t color[NVN_RT_COLOR], depth;
  float vp[4], dr[2];
  int32_t sc[4];
  /* Appended after sc on purpose: existing packet offsets stay valid. */
  uint32_t texsnap[NVN_STAGES][NVN_TEX_PREFIX];
  uint32_t rtsnap[NVN_RT_COLOR], depthsnap;
  uint32_t frame;                                    /* guest presents so far */
  uint32_t color_state;                              /* NVNcolorState word */
  uint64_t blend_state;                              /* NVNblendState word */
  /* Append stage-major address/length pairs. Nothing after the original
     uniform fields (textures, targets, blend state) moves in older readers. */
  struct { uint64_t address, size; } extra_ub[NVN_STAGES][NVN_UB_EXTRA];
  /* Keep all prior fields at their v2 offsets. A separate float preserves
     zero and fractional clears without a sentinel or a quantization step. */
  uint32_t depth_flags;
  float depth_clear;
  /* Append slots 16..31 without moving any existing target, depth or
     uniform fields. Each serial still belongs to its physical binding. */
  uint64_t extra_tex[NVN_STAGES][NVN_TEX_EXTRA];
  uint32_t extra_texsnap[NVN_STAGES][NVN_TEX_EXTRA];
  /* Compute dispatch payload (stage 5 only). */
  uint64_t sbuf_addr[NVN_SBUF_PER_STAGE];
  uint64_t sbuf_size[NVN_SBUF_PER_STAGE];
  uint64_t img[NVN_IMG_PER_STAGE];
  uint32_t imgsnap[NVN_IMG_PER_STAGE];
  /* Per-target blend states (NVNblendState.target selects the MRT slot). */
  uint64_t blend_states[8];
} NvnDrawPacket;
/* Keep the extension detectable from the existing draw-size export.
   Both ends are checked to prevent a padding change masquerading as v2. */
_Static_assert(offsetof(NvnDrawPacket, extra_ub) == 2224 &&
               offsetof(NvnDrawPacket, depth_flags) == 3184 &&
               offsetof(NvnDrawPacket, extra_tex) == 3192 &&
               offsetof(NvnDrawPacket, extra_texsnap) == 3960 &&
               offsetof(NvnDrawPacket, sbuf_addr) == 4344 &&
               offsetof(NvnDrawPacket, sbuf_size) == 4472 &&
               offsetof(NvnDrawPacket, img) == 4600 &&
               offsetof(NvnDrawPacket, imgsnap) == 4728 &&
               offsetof(NvnDrawPacket, blend_states) == 4792 &&
               sizeof(NvnDrawPacket) == 4856, "NVN combined texture packet extension");
static NvnDrawPacket g_draws[NVN_DRAW_SLOTS];
static volatile uint32_t g_draw_seq;
typedef struct { NvnUbImage *image; uint32_t offset, size; } NvnDrawUniform;
static NvnDrawUniform g_draw_uniforms[NVN_DRAW_SLOTS][NVN_STAGES][NVN_UB_PER_STAGE];
static uint8_t g_uniform_scratch[NVN_INLINE_BYTES];
static uint32_t g_uniform_scratch_version;
static void nvn_log_draw_inputs(const NvnDrawPacket *d, uint32_t sequence);

#ifdef __wasm__
/* Only an active replay consumer publishes a limit. Zero leaves native
   diagnostics and replay-disabled workers free to run without a reader. */
static uint32_t g_draw_limit, g_draw_waits;

__attribute__((used)) uint32_t nx_nvn_draw_limit(uint32_t limit) {
  uint32_t old = __atomic_exchange_n(&g_draw_limit, limit, __ATOMIC_RELEASE);
  if (old != limit) __builtin_wasm_memory_atomic_notify((int *)&g_draw_limit, 0x7fffffff);
  return __atomic_load_n(&g_draw_waits, __ATOMIC_RELAXED);
}
#endif

/* Both depth clears and ordinary packets reserve space under the same lock.
   Waiting with the lock held would block uniform snapshot reads in the
   consumer. Recheck after waking, as multiple producers can race for a slot. */
static void lock_draw_slot(void) {
  obj_lock();
#ifdef __wasm__
  uint32_t limit = __atomic_load_n(&g_draw_limit, __ATOMIC_ACQUIRE);
  while (limit && __atomic_load_n(&g_draw_seq, __ATOMIC_RELAXED) >= limit) {
    obj_unlock();
    __atomic_fetch_add(&g_draw_waits, 1, __ATOMIC_RELAXED);
    int status = __builtin_wasm_memory_atomic_wait32((int *)&g_draw_limit, (int)limit, 1000000000LL);
    /* If the worker disappears, resume the bounded ring until a consumer
       publishes fresh space. Never cancel a newer limit on a timeout. */
    if (status == 2 && __atomic_compare_exchange_n(&g_draw_limit, &limit, 0, 0,
                                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      static unsigned timeouts;
      if (__atomic_fetch_add(&timeouts, 1, __ATOMIC_RELAXED) < 4)
        fprintf(stderr, "[draw-ring] replay timeout limit_u32=%u\n", limit);
    }
    obj_lock();
    limit = __atomic_load_n(&g_draw_limit, __ATOMIC_ACQUIRE);
  }
#endif
}

/* A clear occupies a ring slot, but carries no shader or resource bindings.
   Invalidate the prior sequence before recycling any referenced images.
   Leave the slot unpublished until every field, including frame, is set. */
static void nvn_capture_depth_clear(const NvnCbState *s, float value) {
  lock_draw_slot();
  unsigned sequence = __atomic_fetch_add(&g_draw_seq, 1, __ATOMIC_RELAXED) + 1;
  unsigned slot = (sequence - 1) % NVN_DRAW_SLOTS;
  NvnDrawPacket *d = &g_draws[slot];
  __atomic_store_n(&d->seq, 0, __ATOMIC_RELEASE);
  /* The previous occupant can be an ordinary draw with inline versions.
     Clear all owning references before exposing an empty binding table. */
  for (unsigned i = 0; i < NVN_STAGES; i++)
    for (unsigned k = 0; k < NVN_UB_PER_STAGE; k++)
      inline_release(g_draw_uniforms[slot][i][k].image);
  memset(g_draw_uniforms[slot], 0, sizeof g_draw_uniforms[slot]);
  /* Keep the publication word atomic. Reset only the payload, including
     the previous draw's program, geometry and uniform address tables. */
  const size_t payload = offsetof(NvnDrawPacket, indexed);
  memset((uint8_t *)d + payload, 0, sizeof *d - payload);
  d->cb = s->cb;
  d->frame = (uint32_t)g_presents;
  d->depth = s->depth;
  d->depthsnap = s->depthsnap;
  d->depth_flags = NVN_DEPTH_CLEAR;
  d->depth_clear = value;
  __atomic_store_n(&d->seq, sequence, __ATOMIC_RELEASE);
  obj_unlock();
}

static void nvn_capture_draw(NvnCbState *s, uint32_t indexed, uint32_t prim,
                             uint32_t itype, uint32_t count, uint32_t instances,
                             uint32_t first, uint64_t index_addr) {
  lock_draw_slot();
  unsigned slot = __atomic_fetch_add(&g_draw_seq, 1, __ATOMIC_RELAXED);
  NvnDrawPacket *d = &g_draws[slot % NVN_DRAW_SLOTS];
  __atomic_store_n(&d->seq, 0, __ATOMIC_RELEASE);
  for (NvnUbBinding *b = s->inline_uniforms; b; b = b->next) inline_refresh_locked(b);
  for (unsigned stage = 0; stage < NVN_STAGES; stage++) for (unsigned idx = 0; idx < NVN_UB_PER_STAGE; idx++) {
    NvnDrawUniform *u = &g_draw_uniforms[slot % NVN_DRAW_SLOTS][stage][idx];
    inline_release(u->image); memset(u, 0, sizeof *u);
    uint64_t address = s->ub_addr[stage][idx];
    /* Preserve the guest range, even if the separate inline image is
       clipped to the hardware uniform limit. Rewrite empty slots on wrap. */
    if (idx < NVN_UB_PREFIX) {
      d->ub_addr[stage][idx] = address;
      d->ub_size[stage][idx] = s->ub_size[stage][idx];
    } else {
      unsigned extra = idx - NVN_UB_PREFIX;
      d->extra_ub[stage][extra].address = address;
      d->extra_ub[stage][extra].size = s->ub_size[stage][idx];
    }
    uint64_t size = s->ub_size[stage][idx] < NVN_INLINE_BYTES ? s->ub_size[stage][idx] : NVN_INLINE_BYTES;
    for (NvnUbBinding *b = s->inline_uniforms; size && b; b = b->next) {
      NvnUbImage *image = b->image;
      if (address < b->address || address - b->address > image->size || size > image->size - (address - b->address)) continue;
      if (u->image && u->image->serial > image->serial) continue;
      inline_release(u->image); u->image = image; image->refs++;
      u->offset = (uint32_t)(address - b->address); u->size = (uint32_t)size;
    }
    if (!u->image && size) {
      NvnUbImage *image = ub_snapshot_locked(address, (uint32_t)size);
      if (image) { u->image = image; image->refs++; u->offset = 0; u->size = (uint32_t)size; }
    }
  }
  d->indexed = indexed;
  d->prim = prim; d->itype = itype; d->count = count;
  d->instances = instances; d->first = first; d->index_addr = index_addr;
  d->cb = s->cb; d->prog = s->prog;
  d->nva = s->nva; d->nvs = s->nvs; d->nvb = s->nvb; d->ncolor = s->ncolor;
  memcpy(d->va, s->va, sizeof d->va);
  memcpy(d->vs, s->vs, sizeof d->vs);
  memcpy(d->vb_addr, s->vb_addr, sizeof d->vb_addr);
  memcpy(d->vb_size, s->vb_size, sizeof d->vb_size);
  // The live table is contiguous within each stage. The wire format
  // stores two stage-major halves, so bulk copying would mix stages.
  for (unsigned stage = 0; stage < NVN_STAGES; stage++) {
    memcpy(d->tex[stage], s->tex[stage], sizeof d->tex[stage]);
    memcpy(d->texsnap[stage], s->texsnap[stage], sizeof d->texsnap[stage]);
    memcpy(d->extra_tex[stage], s->tex[stage] + NVN_TEX_PREFIX, sizeof d->extra_tex[stage]);
    memcpy(d->extra_texsnap[stage], s->texsnap[stage] + NVN_TEX_PREFIX, sizeof d->extra_texsnap[stage]);
  }
  memcpy(d->rtsnap, s->rtsnap, sizeof d->rtsnap);
  d->depthsnap = s->depthsnap;
  d->frame = (uint32_t)g_presents;
  memcpy(d->color, s->color, sizeof d->color);
  d->depth = s->depth;
  memcpy(d->vp, s->vp, sizeof d->vp);
  memcpy(d->dr, s->dr, sizeof d->dr);
  memcpy(d->sc, s->sc, sizeof d->sc);
  d->color_state = s->color_state;
  d->blend_state = s->blend_state;
  memcpy(d->blend_states, s->blend_states, sizeof d->blend_states);
  /* Overwrite both extension fields on ring wrap, including unbound draws. */
  d->depth_flags = s->depth_state;
  d->depth_clear = 0;
  memset(d->sbuf_addr, 0, sizeof d->sbuf_addr);
  memset(d->sbuf_size, 0, sizeof d->sbuf_size);
  memset(d->img, 0, sizeof d->img);
  memset(d->imgsnap, 0, sizeof d->imgsnap);
  /* TEMP DEBUG: commands after binding the composite. Logging waits for
     obj_unlock; pthread stdio may proxy to JS, which also reads snapshots. */
  int w44 = (int)s->watch44;
  if (w44) s->watch44--;
  NvnDrawPacket diagnostic = *d;
  __atomic_store_n(&d->seq, slot + 1, __ATOMIC_RELEASE);
  obj_unlock();
  // pthread stdio may proxy to the JS worker, which also reads snapshots.
  // Never hold obj_lock while logging or waiting for that proxy.
  if (w44)
    fprintf(stderr, "[w44] draw prog=%#llx count=%u rt0=%u cb=%#llx left=%d\n",
            (unsigned long long)diagnostic.prog, diagnostic.count,
            diagnostic.rtsnap[0], (unsigned long long)diagnostic.cb, w44 - 1);
  nvn_log_draw_inputs(&diagnostic, slot + 1);
}
/* Explicit color clears share the ordered ring (indexed == 3), preserving
   attachment index, channel mask and RGBA value at their command position. */
static void nvn_capture_color_clear(NvnCbState *s, uint32_t index, const float rgba[4], uint32_t mask) {
  lock_draw_slot();
  unsigned slot = __atomic_fetch_add(&g_draw_seq, 1, __ATOMIC_RELAXED);
  NvnDrawPacket *d = &g_draws[slot % NVN_DRAW_SLOTS];
  __atomic_store_n(&d->seq, 0, __ATOMIC_RELEASE);
  for (unsigned i = 0; i < NVN_STAGES; i++)
    for (unsigned k = 0; k < NVN_UB_PER_STAGE; k++)
      inline_release(g_draw_uniforms[slot % NVN_DRAW_SLOTS][i][k].image);
  memset(g_draw_uniforms[slot % NVN_DRAW_SLOTS], 0, sizeof g_draw_uniforms[slot % NVN_DRAW_SLOTS]);
  const size_t payload = offsetof(NvnDrawPacket, indexed);
  memset((uint8_t *)d + payload, 0, sizeof *d - payload);
  d->indexed = 3;
  d->prim = 0xFFFFFFFFu;
  d->count = index;
  d->instances = mask;
  d->cb = s->cb;
  d->ncolor = s->ncolor;
  memcpy(d->rtsnap, s->rtsnap, sizeof d->rtsnap);
  for (int i = 0; i < 4; i++) d->vp[i] = rgba[i];
  d->frame = (uint32_t)g_presents;
  __atomic_store_n(&d->seq, slot + 1, __ATOMIC_RELEASE);
  obj_unlock();
}

/* Compute dispatch shares the ordered draw ring so the replay preserves
   dispatch/render interleaving. indexed == 2 marks a dispatch packet. */
static void nvn_capture_dispatch(NvnCbState *s, uint32_t gx, uint32_t gy, uint32_t gz) {
  lock_draw_slot();
  unsigned slot = __atomic_fetch_add(&g_draw_seq, 1, __ATOMIC_RELAXED);
  NvnDrawPacket *d = &g_draws[slot % NVN_DRAW_SLOTS];
  __atomic_store_n(&d->seq, 0, __ATOMIC_RELEASE);
  for (NvnUbBinding *b = s->inline_uniforms; b; b = b->next) inline_refresh_locked(b);
  for (unsigned stage = 0; stage < NVN_STAGES; stage++) for (unsigned idx = 0; idx < NVN_UB_PER_STAGE; idx++) {
    NvnDrawUniform *u = &g_draw_uniforms[slot % NVN_DRAW_SLOTS][stage][idx];
    inline_release(u->image); memset(u, 0, sizeof *u);
    uint64_t address = s->ub_addr[stage][idx];
    if (idx < NVN_UB_PREFIX) {
      d->ub_addr[stage][idx] = address;
      d->ub_size[stage][idx] = s->ub_size[stage][idx];
    } else {
      unsigned extra = idx - NVN_UB_PREFIX;
      d->extra_ub[stage][extra].address = address;
      d->extra_ub[stage][extra].size = s->ub_size[stage][idx];
    }
    uint64_t size = s->ub_size[stage][idx] < NVN_INLINE_BYTES ? s->ub_size[stage][idx] : NVN_INLINE_BYTES;
    for (NvnUbBinding *b = s->inline_uniforms; size && b; b = b->next) {
      NvnUbImage *image = b->image;
      if (address < b->address || address - b->address > image->size || size > image->size - (address - b->address)) continue;
      if (u->image && u->image->serial > image->serial) continue;
      inline_release(u->image); u->image = image; image->refs++;
      u->offset = (uint32_t)(address - b->address); u->size = (uint32_t)size;
    }
    if (!u->image && size) {
      NvnUbImage *image = ub_snapshot_locked(address, (uint32_t)size);
      if (image) { u->image = image; image->refs++; u->offset = 0; u->size = (uint32_t)size; }
    }
  }
  d->indexed = 2;
  d->prim = 0xFFFFFFFFu;
  d->itype = 0;
  d->count = gx; d->instances = gy; d->first = gz;
  d->index_addr = 0;
  d->cb = s->cb; d->prog = s->prog;
  d->nva = d->nvs = d->nvb = d->ncolor = 0;
  for (unsigned stage = 0; stage < NVN_STAGES; stage++) {
    memcpy(d->tex[stage], s->tex[stage], sizeof d->tex[stage]);
    memcpy(d->texsnap[stage], s->texsnap[stage], sizeof d->texsnap[stage]);
    memcpy(d->extra_tex[stage], s->tex[stage] + NVN_TEX_PREFIX, sizeof d->extra_tex[stage]);
    memcpy(d->extra_texsnap[stage], s->texsnap[stage] + NVN_TEX_PREFIX, sizeof d->extra_texsnap[stage]);
  }
  d->frame = (uint32_t)g_presents;
  d->color_state = 0; d->blend_state = 0;
  d->depth = 0; d->depthsnap = 0; d->depth_flags = 0; d->depth_clear = 0;
  memset(d->rtsnap, 0, sizeof d->rtsnap);
  memcpy(d->sbuf_addr, s->sbuf_addr, sizeof d->sbuf_addr);
  memcpy(d->sbuf_size, s->sbuf_size, sizeof d->sbuf_size);
  memcpy(d->img, s->img, sizeof d->img);
  memcpy(d->imgsnap, s->imgsnap, sizeof d->imgsnap);
  __atomic_store_n(&d->seq, slot + 1, __ATOMIC_RELEASE);
  obj_unlock();
}

/* The guest's latest clear colour and the swapchain cursor. The queue executes
   synchronously on this host, so fences are complete as soon as the guest can
   wait on them, and every acquire hands back the next swapchain slot. */
static float g_last_clear[4];
/* Swapchain texture the guest last presented (see the Present handler); the
   replay blits this texture instead of guessing from the last draw group. */
static uint64_t g_present_storage;
static uint32_t g_present_snapshot;
static uint32_t g_present_w, g_present_h;
/* Publish the entire crop in one atomic read, even if a guest thread
   switches images during replay. Zero selects the full source view. */
static uint64_t g_present_crop;
static uint64_t g_last_clear_mask;
static int g_have_clear;
static uint64_t g_sync_value = 1;

/* Shader keys of the programs the guest sets. The host reads this ring and
   resolves each key against the prebuilt WGSL cache (Phase C2). 64 bytes per
   entry, read by the worker as a typed array over the wasm heap. */
#define NVN_SHADER_KEYS 65536  /* 64 B each: 4 MiB; bursts of new keys must not overwrite unread slots */
typedef struct {
  uint64_t prog;      /* NVNprogram handle */
  uint32_t stage;     /* the control section's +0x714 word */
  uint32_t seq;       /* monotonic; written last */
  uint8_t key[32];
  uint64_t control;   /* diagnostic: control address the key was built from */
  uint64_t code;      /* diagnostic: resolved shader-data address */
} NvnShaderKey;
static NvnShaderKey g_shader_keys[NVN_SHADER_KEYS];
static volatile uint32_t g_shader_key_count;
static uint32_t g_shader_key_seq;

/* Bounded API-level evidence: compare draw-time bytes and program keys with
   what the asynchronous replay later uploads. This never changes guest data. */
static void nvn_log_draw_inputs(const NvnDrawPacket *d, uint32_t sequence) {
  uint32_t target[24];
  static unsigned count;
  if (count >= 64 || !tex_snap_read(d->rtsnap[0], target) ||
      target[5] != 2 || target[9] < 2 || target[15] == 0) return;
  count++;
  uint64_t guest = d->ub_addr[1][0], physical = 0;
  float lod = 0;
  int valid = d->ub_size[1][0] >= 244 && tex_guest_addr(guest, 244, &physical);
  if (valid) memcpy(&lod, nx_mem + physical + 240, 4);
  char keys[2][65] = {{0}, {0}};
  unsigned seen = 0, total = __atomic_load_n(&g_shader_key_count, __ATOMIC_ACQUIRE);
  for (unsigned back = 0; back < total && back < NVN_SHADER_KEYS && seen != 3; back++) {
    const NvnShaderKey *e = &g_shader_keys[(total - 1 - back) % NVN_SHADER_KEYS];
    if (!__atomic_load_n(&e->seq, __ATOMIC_ACQUIRE) || e->prog != d->prog || e->stage > 1 || (seen & (1u << e->stage))) continue;
    for (unsigned j = 0; j < 32; j++) snprintf(keys[e->stage] + j * 2, 3, "%02x", e->key[j]);
    seen |= 1u << e->stage;
  }
  fprintf(stderr, "[draw-input] sequence_u32=%u cb_va=%#llx program_va=%#llx uniform_va=%#llx uniform_phys=%#llx bytes_u64=%llu lod_valid=%d lod_f32=%g target_mip_u32=%u vs=%s ps=%s tid=%u\n",
          sequence, (unsigned long long)d->cb, (unsigned long long)d->prog,
          (unsigned long long)guest, (unsigned long long)physical,
          (unsigned long long)d->ub_size[1][0], valid, (double)lod, target[15],
          keys[0], keys[1], nx_host_tid());
}

/* The SBF tag can be unaligned. Only inspect direct, backed guest memory
   here, including when testing a speculative pool-relative address. */
static int nvn_sbf_at(uint64_t addr, uint32_t len) {
  uint32_t magic;
  if (addr < NX_NULL_PAGE || addr >= NX_ALIAS_BASE || len < sizeof magic ||
      addr + len > nx_mem_size) return 0;
  memcpy(&magic, nx_mem + addr, sizeof magic);
  return magic == 0x12345678u;
}

/* sha256(control[:key_len] || code[:code_len]) — the name the translator's
   prebuilt output carries (games/totk/.../nvn_mtl.m shader_key_of). */
static void nvn_record_shader_key(Ctx *c, uint64_t prog, int idx, uint64_t control, uint64_t data) {
  /* TEMP DEBUG: why a window-chain program has no shader keys. */
  if (prog == 0xa538a278ull) {
    static unsigned pss;
    if (pss++ < 8)
      fprintf(stderr, "[pss0] idx=%d control=%#llx data=%#llx\n", idx,
              (unsigned long long)control, (unsigned long long)data);
  }
  if (!control || !data || control >= NX_ALIAS_BASE || data >= NX_ALIAS_BASE) {
    if (prog == 0xa538a278ull) {
      static unsigned d0;
      if (d0++ < 4) fprintf(stderr, "[pss-drop] bad control/data\n");
    }
    return;
  }
  if (control + 0x720 > nx_mem_size) {
    if (prog == 0xa538a278ull) {
      static unsigned d1;
      if (d1++ < 4) fprintf(stderr, "[pss-drop] control range\n");
    }
    return;
  }
  uint64_t ch = nx_g2p(control, 0x720, c->pc);
  uint32_t size, len, stage;
  memcpy(&size, nx_mem + ch + 0x20, 4);
  memcpy(&len, nx_mem + ch + 0x704, 4);
  memcpy(&stage, nx_mem + ch + 0x714, 4);
  uint32_t key_len = (size >= 0x7cc && size < 0x880) ? size : 0x880;
  if (!len || len > (16u << 20) || stage > 5) {
    if (prog == 0xa538a278ull) {
      static unsigned d2;
      if (d2++ < 4) fprintf(stderr, "[pss-drop] len=%u stage=%u\n", len, stage);
    }
    return;
  }
  if (control + key_len > nx_mem_size || data + len > nx_mem_size) {
    if (prog == 0xa538a278ull) {
      static unsigned d3;
      if (d3++ < 4) fprintf(stderr, "[pss-drop] hash range control=%#llx data=%#llx len=%u\n",
                            (unsigned long long)control, (unsigned long long)data, len);
    }
    return;
  }
  uint64_t kh = nx_g2p(control, key_len, c->pc);
  /* A pool-relative offset is local to its allocation. Multiple programs
     can use the same offset and distinct SBF payloads. Resolve each binding
     against live pools, preferring the closest matching one to the program. */
  uint64_t code = data;
  if (data < 0x10000000ull && !nvn_sbf_at(data, len)) {
    uint64_t best = 0, bestd = ~0ull;
    for (unsigned k = 0; k < g_obj_count; k++) {
      NvnObj *p = &g_obj[k];
      /* Ignore lookalike headers in the next allocation. An unknown
         pool size still needs to pass the guest memory bounds check. */
      if (p->kind != O_MEMPOOL || !p->a || p->a >= NX_ALIAS_BASE ||
          (p->b && data + len > p->b)) continue;
      uint64_t cand = p->a + data;
      uint64_t d = cand > prog ? cand - prog : prog - cand;
      if (d < bestd && nvn_sbf_at(cand, len)) { bestd = d; best = cand; }
    }
    if (best) code = best;
    if (!best) {
      /* Bounded diagnosis: a pool-relative data pointer that matched no
         mempool (compute shaders currently end up here and hash zeros).
         Print the pointer and candidate object bases once per slot. */
      static unsigned unmatch;
      if (unmatch++ < 8) {
        fprintf(stderr, "[sk] unresolved data=%#llx prog=%#llx len=%u stage=%u\n",
                (unsigned long long)data, (unsigned long long)prog, len, stage);
        unsigned shown = 0;
        for (unsigned k = 0; k < g_obj_count && shown < 8; k++) {
          NvnObj *p = &g_obj[k];
          if (!p->a || p->a >= NX_ALIAS_BASE) continue;
          if (p->kind != O_MEMPOOL && p->kind != O_BUFFER) continue;
          fprintf(stderr, "[sk]  kind=%u a=%#llx b=%#llx c=%#llx\n",
                  (unsigned)p->kind, (unsigned long long)p->a,
                  (unsigned long long)p->b, (unsigned long long)p->c);
          shown++;
        }
      }
    }
  }
  if (code + len > nx_mem_size) {
    if (prog == 0xa538a278ull) {
      static unsigned d4;
      if (d4++ < 4) fprintf(stderr, "[pss-drop] resolved code range code=%#llx len=%u\n",
                            (unsigned long long)code, len);
    }
    return;
  }
  uint64_t dh = nx_g2p(code, len, c->pc);
  nx_sha256_ctx sc;
  uint8_t md[32];
  nx_sha256_init(&sc);
  nx_sha256_update(&sc, nx_mem + kh, key_len);
  nx_sha256_update(&sc, nx_mem + dh, len);
  nx_sha256_final(&sc, md);
  unsigned slot = __atomic_fetch_add(&g_shader_key_count, 1, __ATOMIC_RELAXED);
  NvnShaderKey *e = &g_shader_keys[slot % NVN_SHADER_KEYS];
  e->prog = prog;
  e->stage = stage;
  memcpy(e->key, md, 32);
  e->control = control;
  e->code = code;
  if (prog == 0xa538a278ull) { /* TEMP DEBUG */
    static unsigned pss1;
    if (pss1++ < 4) {
      char hex[17];
      for (int j = 0; j < 8; j++) snprintf(hex + j * 2, 3, "%02x", md[j]);
      fprintf(stderr, "[pss1] stage=%u key=%s control=%#llx code=%#llx\n",
              stage, hex, (unsigned long long)control, (unsigned long long)code);
    }
  }
  /* Publish last with a release store: the host scans the ring and treats a
     seq above its high-water mark as a complete record. */
  uint32_t seq = __atomic_add_fetch(&g_shader_key_seq, 1, __ATOMIC_RELAXED);
  __atomic_store_n(&e->seq, seq, __ATOMIC_RELEASE);
}

static int name_is(const char *n, const char *s) { return strcmp(n, s) == 0; }
static int name_has(const char *n, const char *s) { return strstr(n, s) != NULL; }

static NvnObj *nvn_obj(uint64_t key, int kind, int create) {
  uint32_t h = obj_hash(key, kind), free_slot = 0;
  obj_lock();
  for (uint32_t probe = 0; probe < NVN_OBJ_HASH; probe++) {
    uint32_t slot = (h + probe) & (NVN_OBJ_HASH - 1);
    if (!g_obj_hash[slot]) { free_slot = slot; break; }
    NvnObj *o = &g_obj[g_obj_hash[slot] - 1];
    if (o->key == key && o->kind == kind) { obj_unlock(); return o; }
  }
  if (!create || !free_slot || g_obj_count == NVN_MAX_OBJS) { obj_unlock(); return NULL; }
  NvnObj *o = &g_obj[g_obj_count];
  memset(o, 0, sizeof *o);
  o->key = key;
  o->kind = kind;
  g_obj_hash[free_slot] = ++g_obj_count;
  obj_unlock();
  return o;
}

/* Texture builder and texture state live in the guest's own NVN object memory:
   BOTW copies builders/textures by value, so a host table keyed by pointer
   loses state. Both objects are packed at a 0x38 stride, hence the compact
   44-byte layout (a wider one would spill into the neighbouring object).
   Magic distinguishes a builder (NXB) from an initialized texture (NXT); the
   texture magic is the "valid" bit. */
#define NX_TXB_MAGIC 0x4254584Eu
#define NX_TXT_MAGIC 0x5854584Eu
typedef struct {
  uint32_t magic;      /*  0 */
  uint32_t format;     /*  4 */
  uint32_t width;      /*  8 */
  uint32_t height;     /* 12 */
  uint32_t depth;      /* 16 */
  uint32_t tsl;        /* 20: target | samples<<8 | levels<<16 */
  uint32_t swz_pkg;    /* 24: swizzle | pkg<<16 */
  uint32_t stride;     /* 28 */
  uint32_t flags;      /* 32 */
  uint32_t pool;       /* 36: NVNmemoryPool* (low 32; guest VAs are < 4 GiB) */
  uint32_t off;        /* 40 */
} NvnTexState;         /* 44 bytes */

static inline uint32_t ts_target(const NvnTexState *s) { return s->tsl & 0xFF; }
static inline uint32_t ts_samples(const NvnTexState *s) { return (s->tsl >> 8) & 0xFF; }
static inline uint32_t ts_levels(const NvnTexState *s) { return (s->tsl >> 16) & 0xFF; }
static inline void ts_set_target(NvnTexState *s, uint32_t v) { s->tsl = (s->tsl & ~0xFFu) | (v & 0xFF); }
static inline void ts_set_samples(NvnTexState *s, uint32_t v) { s->tsl = (s->tsl & ~0xFF00u) | ((v & 0xFF) << 8); }
static inline void ts_set_levels(NvnTexState *s, uint32_t v) { s->tsl = (s->tsl & ~0xFF0000u) | ((v & 0xFF) << 16); }
static inline uint32_t ts_swz(const NvnTexState *s) { return s->swz_pkg & 0xFFFF; }
static inline uint32_t ts_pkg(const NvnTexState *s) { return (s->swz_pkg >> 16) & 0xFF; }
static inline void ts_set_swz(NvnTexState *s, uint32_t v) { s->swz_pkg = (s->swz_pkg & 0xFFFF0000u) | (v & 0xFFFF); }
static inline void ts_set_pkg(NvnTexState *s, uint32_t v) { s->swz_pkg = (s->swz_pkg & 0xFFFFu) | ((v & 0xFF) << 16); }

static NvnTexState *tex_state(Ctx *c, uint64_t guest, int create) {
  if (!guest) return NULL;
  uint64_t p = nx_g2p(guest, sizeof(NvnTexState), c->pc);
  if (p > nx_mem_size || sizeof(NvnTexState) > nx_mem_size - p) return NULL;
  NvnTexState *s = (NvnTexState *)(nx_mem + p);
  if (s->magic != NX_TXB_MAGIC && s->magic != NX_TXT_MAGIC) {
    if (!create) return NULL;
    memset(s, 0, sizeof *s);
    s->magic = NX_TXB_MAGIC;
    s->width = s->height = s->depth = 1;
    ts_set_levels(s, 1); ts_set_samples(s, 1); ts_set_swz(s, 0x5432);
  }
  return s;
}

static NxNvnLayout tex_storage_layout(Ctx *c, uint64_t guest, int kind) {
  NvnTexState *s = tex_state(c, guest, 0);
  NvnObj *o = s ? NULL : nvn_obj(guest, kind, 0);
  NxNvnLayoutDesc d = {0};
  if (s) {
    d = (NxNvnLayoutDesc){s->format, ts_target(s), s->width, s->height, s->depth,
      ts_levels(s), ts_samples(s), s->flags, s->stride, ts_pkg(s)};
  } else if (o) {
    d = (NxNvnLayoutDesc){(uint32_t)o->d, (uint32_t)o->i4, (uint32_t)o->i0,
      (uint32_t)o->i1, (uint32_t)o->i2, (uint32_t)o->i3, (uint32_t)o->i5,
      (uint32_t)o->i6, (uint32_t)(o->e >> 32), (uint32_t)o->i7};
  }
  NxNvnLayout layout = nx_nvn_layout(d);
  static unsigned logged;
  if (logged++ < 12)
    fprintf(stderr, "[nvn-layout] object_va=%#llx kind=%d fmt=%#x %ux%ux%u target=%u levels=%u size=%#llx align=%u lr=%#llx tid=%u\n",
            (unsigned long long)guest, kind, d.format, d.width, d.height, d.depth,
            d.target, d.levels, (unsigned long long)layout.size, layout.align,
            (unsigned long long)c->x[30], nx_host_tid());
  if ((d.flags & 0x20) && !(d.flags & 0x50) && d.target != 10) {
    static unsigned sparse;
    if (sparse++ < 8)
      fprintf(stderr, "[nvn-layout] sparse tile padding not implemented object_va=%#llx lr=%#llx\n",
              (unsigned long long)guest, (unsigned long long)c->x[30]);
  }
  if (!layout.bpb) {
    static unsigned unknown;
    if (unknown++ < 8)
      fprintf(stderr, "[nvn-layout] unsupported format=%#x object_va=%#llx lr=%#llx\n",
              d.format, (unsigned long long)guest, (unsigned long long)c->x[30]);
  }
  return layout;
}

/* Copy-safe window builders own their texture-pointer array, as the NVN
   setter copies it immediately. Windows freeze descriptors at Initialize;
   later pool registration/object reuse must not change present identity. */
#define NX_WIN_BUILDER_MAGIC 0x4e585742u
#define NX_WINDOW_MAGIC 0x4e58574eu
typedef struct {
  uint32_t magic, count;
  uint64_t native, texture[4];
  int32_t interval;
  uint32_t reserved;
} NvnWinBuilderState;
typedef struct {
  NvnWinBuilderState builder;
  uint32_t snapshot[4], next;
  uint32_t crop[4]; /* x, y, width, height in window texture pixels */
} NvnWinState;
_Static_assert(sizeof(NvnWinBuilderState) <= 64, "NVNwindowBuilder opaque size");
_Static_assert(sizeof(NvnWinState) <= 384, "NVNwindow opaque size");
static NvnWinBuilderState *win_builder_state(Ctx *c, uint64_t guest, int create) {
  if (!guest) return NULL;
  NvnWinBuilderState *b = (NvnWinBuilderState *)(nx_mem + nx_g2p(guest, sizeof *b, c->pc));
  if (b->magic != NX_WIN_BUILDER_MAGIC) {
    if (!create) return NULL;
    memset(b, 0, sizeof *b); b->magic = NX_WIN_BUILDER_MAGIC; b->interval = 1;
  }
  return b;
}
static NvnWinState *win_state(Ctx *c, uint64_t guest) {
  if (!guest) return NULL;
  NvnWinState *w = (NvnWinState *)(nx_mem + nx_g2p(guest, sizeof *w, c->pc));
  return w->builder.magic == NX_WINDOW_MAGIC ? w : NULL;
}

static uint64_t guest_str_at(Ctx *c, uint64_t a, char *buf, size_t cap) {
  if (!a) { buf[0] = 0; return 0; }
  uint64_t p = nx_g2p(a, 1, c->pc);
  size_t i = 0;
  while (i + 1 < cap && p + i < nx_mem_size && nx_mem[p + i]) { buf[i] = (char)nx_mem[p + i]; i++; }
  buf[i] = 0;
  return i;
}

static uint8_t classify(const char *n) {
  if (name_is(n, "nvnDeviceGetProcAddress")) return K_PROC_ADDR;
  if (name_is(n, "nvnDeviceGetInteger")) return K_DEVICE_INT;
  if (name_is(n, "nvnWindowAcquireTexture")) return K_WINDOW_ACQ;
  if (name_is(n, "nvnQueueAcquireTexture")) return K_QUEUE_ACQ;
  if (name_is(n, "nvnSyncWait")) return K_SYNC_WAIT;
  if (name_is(n, "nvnQueueFenceSync")) return K_FENCE_SYNC;
  if (name_has(n, "BuilderSet") || name_has(n, "SetDebugLabel") ||
      name_has(n, "SetDefaults") || name_has(n, "SetFlags") ||
      name_has(n, "SetDevice") || name_has(n, "SetStorage") ||
      name_has(n, "SetMemoryPool") || name_has(n, "SetSize") ||
      name_has(n, "SetWidth") || name_has(n, "SetHeight") ||
      name_has(n, "SetDepth") || name_has(n, "SetFormat") ||
      name_has(n, "SetLevels") || name_has(n, "SetSamples") ||
      name_has(n, "SetTarget") || name_has(n, "SetStride") ||
      name_has(n, "SetSwizzle") || name_has(n, "SetNativeWindow") ||
      name_has(n, "SetTextures") || name_has(n, "SetPresentInterval") ||
      name_has(n, "SetPackagedTexture") || name_has(n, "SetGLTextureName") ||
      name_has(n, "SetDepthStencilMode") || name_has(n, "SetQueueMemory") ||
      name_has(n, "SetCommandMemorySize") || name_has(n, "SetComputeMemorySize") ||
      name_has(n, "SetControlMemorySize") || name_has(n, "SetCommandFlushThreshold") ||
      name_has(n, "AddCommandMemory") || name_has(n, "AddControlMemory") ||
      name_has(n, "AddComputeMemory") ||
      name_has(n, "Clear") || name_has(n, "Begin") ||
      name_has(n, "Draw") || name_has(n, "Dispatch") ||
      name_has(n, "Bind") || name_has(n, "SetVertex") ||
      name_has(n, "SetIndex") || name_has(n, "SetPrimitive") ||
      name_has(n, "SetViewport") || name_has(n, "SetScissor") ||
      name_has(n, "SetDepth") || name_has(n, "SetStencil") ||
      name_has(n, "SetColor") || name_has(n, "SetBlend") ||
      name_has(n, "SetAlpha") || name_has(n, "SetCull") ||
      name_has(n, "SetFrontFace") || name_has(n, "SetLine") ||
      name_has(n, "SetPoint") || name_has(n, "SetRaster") ||
      name_has(n, "SetMultisample") || name_has(n, "SetSampler") ||
      name_has(n, "SetTexture") || name_has(n, "SetImage") ||
      name_has(n, "SetUniform") || name_has(n, "SetProgram") ||
      name_has(n, "SetRenderTargets") || name_has(n, "SetTransformFeedback") ||
      name_has(n, "SetPatch") || name_has(n, "SetConservative") ||
      name_has(n, "SetCoverage") || name_has(n, "SetLogicOp") ||
      name_has(n, "SetDepthBounds") || name_has(n, "SetPointSize") ||
      name_has(n, "SetStencilBounds") || name_has(n, "SetColorWrite") ||
      name_has(n, "SetDepthWrite") || name_has(n, "SetStencilWrite") ||
      name_has(n, "Barrier") || name_has(n, "FlushMappedRange") ||
      name_has(n, "Invalidate") || name_has(n, "Present") ||
      name_has(n, "Submit") || name_has(n, "Flush") || name_has(n, "Finish"))
    return K_VOID;
  if (name_has(n, "Initialize")) return K_TRUE;
  if (name_has(n, "RegisterFastClear") || name_has(n, "SetEventValue") ||
      name_has(n, "GetEventValue") || name_has(n, "SetSync") ||
      name_has(n, "Query") || name_has(n, "GetError"))
    return K_TRUE;
  if (name_has(n, "Get")) return K_GET_VALUE;
  return K_GENERIC;
}

static NvnProc *proc_find(const char *name) {
  for (unsigned i = 0; i < g_proc_count; i++)
    if (!strcmp(g_proc[i].name, name)) return &g_proc[i];
  if (g_proc_count == NVN_MAX_PROCS) return NULL;
  NvnProc *p = &g_proc[g_proc_count];
  snprintf(p->name, sizeof p->name, "%s", name);
  p->kind = classify(name);
  g_proc_count++;
  return p;
}

static uint64_t proc_addr(const NvnProc *p) {
  return NVN_ENTRY_BASE + (uint64_t)(p - g_proc) * NVN_ENTRY_STRIDE;
}

/* Keep the source allocation intact. The crop is a presentation property
   and must not change texture layout, render targets or viewport state. */
static void window_crop(Ctx *c, NvnWinState *w, int setter) {
  if (!w) return;
  uint32_t words[24];
  if (!tex_snap_read(w->snapshot[0], words)) return;
  if (!setter) {
    // NVNrectangle consists of four consecutive 32-bit integers.
    uint32_t full[] = {0, 0, words[6], words[7]};
    uint64_t out = c->x[1];
    if (out) memcpy(nx_mem + nx_g2p(out, sizeof full, c->pc),
                    w->crop[2] ? w->crop : full, sizeof full);
    return;
  }
  uint32_t x = c->x[1], y = c->x[2], width = c->x[3], height = c->x[4];
  // Subtract only after checking the origin. Negative guest arguments
  // arrive as large unsigned values and cannot wrap into the valid range.
  if (x > words[6] || y > words[7] || !width || !height ||
      width > words[6] - x || height > words[7] - y ||
      (x | y | width | height) > UINT16_MAX) {
    static unsigned invalid;
    if (__atomic_fetch_add(&invalid, 1, __ATOMIC_RELAXED) < 4)
      fprintf(stderr, "[window-crop] invalid %u,%u %ux%u on %ux%u\n",
              x, y, width, height, words[6], words[7]);
    return;
  }
  uint32_t rect[] = {x, y, width, height};
  memcpy(w->crop, rect, sizeof rect);
  static unsigned changes;
  if (__atomic_fetch_add(&changes, 1, __ATOMIC_RELAXED) < 8)
    fprintf(stderr, "[window-crop] win=%#llx %u,%u %ux%u on %ux%u\n",
            (unsigned long long)c->x[0], x, y, width, height, words[6], words[7]);
}

/* Object-visible semantics. Returns 1 when handled. */
static int nvn_specific(Ctx *c, NvnProc *p) {
  const char *n = p->name;
  uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2], a3 = c->x[3];
  uint64_t a4 = c->x[4], a5 = c->x[5], a6 = c->x[6], a7 = c->x[7];

  if (name_is(n, "nvnCommandBufferBindDepthStencilState")) {
    /* Snapshot at bind time. Guest code can edit or reuse the descriptor
       before the first draw. Stencil operations remain independent. */
    NvnCbState *s = cb_state(a0);
    uint64_t address;
    /* A state pointer is a guest VA, not a packed texture handle.
       Reject upper bits before the shared address translator sees it. */
    if (a1 && a1 <= UINT32_MAX && tex_guest_addr(a1, 4, &address)) {
      uint32_t word;
      memcpy(&word, nx_mem + address, sizeof word);
      s->depth_state = NVN_DEPTH_BOUND | (word & 0x3fu);
    } else {
      /* Never reuse the previous binding after an unreadable guest pointer. */
      s->depth_state = 0;
      static unsigned invalid;
      if (__atomic_fetch_add(&invalid, 1, __ATOMIC_RELAXED) < 4)
        fprintf(stderr, "[depth-bind] invalid state_va=%#llx\n", (unsigned long long)a1);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferClearDepthStencil")) {
    /* AAPCS64 assigns the float to s0 and the depth mask to w1.
       Stencil-only clears must not alter any depth subresource. */
    const NvnCbState *s = cb_state(a0);
    if ((a1 & 0xffu) && s->depthsnap)
      nvn_capture_depth_clear(s, c->v[0].fs[0]);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindBlendState") ||
      name_is(n, "nvnCommandBufferBindColorState") ||
      name_is(n, "nvnCommandBufferSetBlendState") ||
      name_is(n, "nvnCommandBufferSetColorState")) {
    /* Capture the per-command-buffer blend/color state so the replay can
       reproduce alpha blending.  The engine binds it through
       BindColorState/BindBlendState (K_VOID would drop it). */
    static unsigned bln;
    uint64_t st = a1;
    uint32_t cw = (st && st + 4 <= nx_mem_size) ? nx_ld32(c, st) : 0;
    uint64_t bw = (st && st + 8 <= nx_mem_size) ? nx_ld64(c, st) : 0;
    NvnCbState *cs = cb_state(a0);
    if (name_is(n, "nvnCommandBufferBindBlendState") ||
        name_is(n, "nvnCommandBufferSetBlendState")) {
      cs->blend_states[bw & 7] = bw;
      cs->blend_state = cs->blend_states[0];
    } else cs->color_state = cw;
    if (bln++ < 8)
      fprintf(stderr, "[bl] %s state=%#llx color=%#x blend=%#llx st=%u\n", n,
              (unsigned long long)st, cw, (unsigned long long)bw,
              (unsigned)nx_ld32(c, 0x3c9f420ull));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowPresentTexture") || name_is(n, "nvnQueuePresentTexture")) {
    uint64_t guest = name_is(n, "nvnWindowPresentTexture") ? a0 : a1;
    uint32_t idx = (uint32_t)(name_is(n, "nvnWindowPresentTexture") ? a1 : a2);
    NvnWinState *window = win_state(c, guest);
    uint32_t words[24];
    if (window && idx < window->builder.count && tex_snap_read(window->snapshot[idx], words)) {
      g_present_snapshot = window->snapshot[idx];
      g_present_storage = words[0] | (uint64_t)words[1] << 32;
      g_present_w = words[6]; g_present_h = words[7];
      // All four validated components fit in one Wasm i64, low lane first.
      const uint32_t *r = window->crop;
      uint64_t crop = r[0] | (uint64_t)r[1] << 16 | (uint64_t)r[2] << 32 | (uint64_t)r[3] << 48;
      __atomic_store_n(&g_present_crop, crop, __ATOMIC_RELEASE);
      static unsigned pn;
      if (pn++ < 8)
        fprintf(stderr, "[pres] win=%#llx idx=%u tex=%#llx snapshot=%u storage=%#llx %ux%u\n",
                (unsigned long long)guest, idx, (unsigned long long)window->builder.texture[idx],
                window->snapshot[idx], (unsigned long long)g_present_storage, g_present_w, g_present_h);
    } else {
      g_present_storage = 0; g_present_w = g_present_h = 0;
      g_present_snapshot = 0;
      __atomic_store_n(&g_present_crop, 0, __ATOMIC_RELEASE);
      static unsigned invalid;
      if (invalid++ < 8)
        fprintf(stderr, "[pres] invalid window_va=%#llx index=%u lr=%#llx\n",
                (unsigned long long)guest, idx, (unsigned long long)c->x[30]);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferEndRecording")) {
    uint64_t h = NVN_CMD_HANDLE_BASE + ++g_cmd_serial;
    if (g_cmd_map_n < 65536) {
      g_cmd_map[g_cmd_map_n].handle = h;
      g_cmd_map[g_cmd_map_n].cb = a0;
      g_cmd_map_n++;
    }
    static unsigned en;
    if (en++ < 12)
      fprintf(stderr, "[cbh] end cb=%#llx handle=%#llx slot=%u\n",
              (unsigned long long)a0, (unsigned long long)h, g_cmd_map_n - 1);
    c->x[0] = h;
    return 1;
  }
  if (name_is(n, "nvnCommandBufferCallCommands")) {
    /* (cb, count, handle-array): inspect which secondary buffers are invoked
       and whether draw packets were captured from them.  Keep the existing
       no-op return semantics until this evidence establishes replay needs. */
    static unsigned cn;
    for (uint64_t i = 0; i < a1 && i < 8; i++) {
      uint64_t h = (a2 && a2 + (i + 1) * 8 <= nx_mem_size)
        ? nx_ld64(c, a2 + i * 8) : 0;
      uint64_t cb = 0; unsigned slot = 0xffffffffu;
      for (unsigned k = 0; k < g_cmd_map_n; k++)
        if (g_cmd_map[k].handle == h) { cb = g_cmd_map[k].cb; slot = k; break; }
      unsigned nd = 0;
      uint32_t end = __atomic_load_n(&g_draw_seq, __ATOMIC_ACQUIRE);
      uint32_t start = end > NVN_DRAW_SLOTS ? end - NVN_DRAW_SLOTS : 0;
      for (uint32_t q = start; q < end; q++) {
        NvnDrawPacket *d = &g_draws[q % NVN_DRAW_SLOTS];
        /* This diagnostic counts draws, whereas the sequence also covers
           non-drawing commands such as depth clears. */
        if (__atomic_load_n(&d->seq, __ATOMIC_ACQUIRE) == q + 1 &&
            d->cb == cb && !(d->depth_flags & NVN_DEPTH_CLEAR)) nd++;
      }
      if (cb) {
        static uint64_t seen_cb[64]; static unsigned seen_n;
        int dup = 0;
        for (unsigned z = 0; z < seen_n; z++) if (seen_cb[z] == cb) { dup = 1; break; }
        if (!dup && seen_n < 64) {
          seen_cb[seen_n++] = cb;
          NvnCbState *csx = cb_state(cb);
          unsigned ntx = 0, nub = 0, nrt = 0;
          uint64_t rtguest = 0; uint32_t rtfmt = 0, rtw = 0, rth = 0;
          NvnObj *rto = csx->color[0] ? nvn_obj(csx->color[0], O_TEXTURE, 0) : NULL;
          if (rto) {
            NvnObj *rp = rto->a ? nvn_obj(rto->a, O_MEMPOOL, 0) : NULL;
            rtguest = (rp && rp->a) ? rp->a + rto->b : 0;
            rtfmt = (uint32_t)rto->d;
            rtw = rto->i0 > 0 ? (uint32_t)rto->i0 : 0;
            rth = rto->i1 > 0 ? (uint32_t)rto->i1 : 0;
          }
          for (unsigned s = 0; s < NVN_STAGES; s++) {
            for (unsigned j = 0; j < NVN_TEX_PER_STAGE; j++) if (csx->tex[s][j]) ntx++;
            for (unsigned j = 0; j < NVN_UB_PER_STAGE; j++) if (csx->ub_addr[s][j]) nub++;
          }
          for (unsigned j = 0; j < NVN_RT_COLOR; j++) if (csx->color[j]) nrt++;
          fprintf(stderr, "[ccx] cb=%#llx prog=%#llx tex=%u ub=%u rt=%u color0=%#llx rt0=%u depth=%u drawRing=%u "
                          "rto=%#llx guest=%#llx fmt=%#x %ux%u\n",
                  (unsigned long long)cb, (unsigned long long)csx->prog, ntx, nub, nrt,
                  (unsigned long long)csx->color[0], csx->rtsnap[0], csx->depthsnap, nd,
                  (unsigned long long)(csx->color[0]), (unsigned long long)rtguest,
                  rtfmt, rtw, rth);
        }
      }
      if (cn++ < 24) {
        NvnCbState *ps = cb_state(a0);
        NvnCbState *cs = cb ? cb_state(cb) : NULL;
        unsigned pt = 0, ct = 0, pu = 0, cu = 0, pr = 0, cr = 0;
        if (ps) {
          for (unsigned s = 0; s < NVN_STAGES; s++)
            for (unsigned j = 0; j < NVN_TEX_PER_STAGE; j++) if (ps->tex[s][j]) pt++;
          for (unsigned s = 0; s < NVN_STAGES; s++)
            for (unsigned j = 0; j < NVN_UB_PER_STAGE; j++) if (ps->ub_addr[s][j]) pu++;
          for (unsigned j = 0; j < NVN_RT_COLOR; j++) if (ps->color[j]) pr++;
        }
        if (cs) {
          for (unsigned s = 0; s < NVN_STAGES; s++)
            for (unsigned j = 0; j < NVN_TEX_PER_STAGE; j++) if (cs->tex[s][j]) ct++;
          for (unsigned s = 0; s < NVN_STAGES; s++)
            for (unsigned j = 0; j < NVN_UB_PER_STAGE; j++) if (cs->ub_addr[s][j]) cu++;
          for (unsigned j = 0; j < NVN_RT_COLOR; j++) if (cs->color[j]) cr++;
        }
        fprintf(stderr, "[cc] parent=%#llx n=%llu h=%#llx slot=%u child=%#llx draws=%u "
                        "prog=%#llx/%#llx tex=%u/%u ub=%u/%u rt=%u/%u depth=%#x/%#x blend=%#llx/%#llx\n",
                (unsigned long long)a0, (unsigned long long)i,
                (unsigned long long)h, slot, (unsigned long long)cb, nd,
                (unsigned long long)(ps ? ps->prog : 0ull),
                (unsigned long long)(cs ? cs->prog : 0ull), pt, ct, pu, cu, pr, cr,
                ps ? ps->depthsnap : 0, cs ? cs->depthsnap : 0,
                (unsigned long long)(ps ? ps->blend_state : 0ull),
                (unsigned long long)(cs ? cs->blend_state : 0ull));
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferReportCounter")) {
    /* The GPU reports a monotonic timestamp into the counter slot the guest
       handed us ((cb, counter kind, address)).  Our command stream executes
       synchronously, so write the value now; keep it strictly increasing so a
       start/end pair always yields a positive delta. */
    uint64_t addr = a2 >= 0x10000ull ? a2 : (a1 >= 0x10000ull ? a1 : 0);
    if (addr && addr + 8 <= nx_mem_size) {
      static uint64_t last;
      uint64_t now = (nx_read_counter() * 1250ull) / 24ull;
      if (now <= last) now = last + 1;
      last = now;
      nx_st64(c, addr, now);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferResetCounter")) {
    /* Reset marker: nothing guest-visible to clear in our synchronous stream. */
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMemoryPoolBuilderSetStorage")) {
    NvnObj *o = nvn_obj(a0, O_MPB, 1);
    if (o) { o->a = a1; o->b = a2; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMemoryPoolInitialize")) {
    NvnObj *b = nvn_obj(a1, O_MPB, 0), *o = nvn_obj(a0, O_MEMPOOL, 1);
    if (o && b) { o->a = b->a; o->b = b->b; o->c = b->c; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnMemoryPoolGetCpuAddress") || name_is(n, "nvnMemoryPoolGetGpuAddress") ||
      name_is(n, "nvnMemoryPoolGetBufferAddress")) {
    /* Shader tables add byte offsets to this base, including offset zero.
       Keep it in the same guest address space as nvnBufferGetAddress. */
    NvnObj *o = nvn_obj(a0, O_MEMPOOL, 0);
    c->x[0] = o ? o->a : 0;
    if (name_is(n, "nvnMemoryPoolGetBufferAddress")) {
      static unsigned reported;
      if (reported++ < 4)
        fprintf(stderr, "[nvn-pool] pool=%#llx base=%#llx\n",
                (unsigned long long)a0, (unsigned long long)c->x[0]);
    }
    return 1;
  }
  if (name_is(n, "nvnMemoryPoolGetSize")) {
    NvnObj *o = nvn_obj(a0, O_MEMPOOL, 0); c->x[0] = o ? o->b : 0; return 1;
  }
  if (name_is(n, "nvnBufferBuilderSetStorage")) {
    NvnObj *o = nvn_obj(a0, O_BUFFB, 1);
    if (o) { o->a = a1; o->b = a2; o->c = a3; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnBufferInitialize")) {
    NvnObj *b = nvn_obj(a1, O_BUFFB, 0), *o = nvn_obj(a0, O_BUFFER, 1);
    if (o && b) { o->a = b->a; o->b = b->b; o->c = b->c; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnBufferGetAddress")) {
    NvnObj *o = nvn_obj(a0, O_BUFFER, 0);
    NvnObj *pool = o ? nvn_obj(o->a, O_MEMPOOL, 0) : NULL;
    c->x[0] = (o && pool) ? pool->a + o->b : 0;
    return 1;
  }
  if (name_is(n, "nvnBufferGetSize")) {
    NvnObj *o = nvn_obj(a0, O_BUFFER, 0); c->x[0] = o ? o->c : 0; return 1;
  }
  if (name_is(n, "nvnBufferGetMemoryPool")) {
    NvnObj *o = nvn_obj(a0, O_BUFFER, 0); c->x[0] = o ? o->a : 0; return 1;
  }
  if (name_is(n, "nvnBufferMap")) {
    /* void* nvnBufferMap(buffer): the CPU address of the buffer's storage —
       the same guest address nvnBufferGetAddress reports. Returning 0 here
       dropped every CPU write the game made through the mapping (the boot
       screen's vertex and index data were all zeros). */
    NvnObj *o = nvn_obj(a0, O_BUFFER, 0);
    NvnObj *pool = o ? nvn_obj(o->a, O_MEMPOOL, 0) : NULL;
    c->x[0] = (o && pool) ? pool->a + o->b : 0;
    return 1;
  }
  if (name_is(n, "nvnMemoryPoolMap")) {
    /* void* nvnMemoryPoolMap(pool): CPU address of the pool's storage. */
    NvnObj *o = nvn_obj(a0, O_MEMPOOL, 0);
    c->x[0] = o ? o->a : 0;
    return 1;
  }
  if (name_is(n, "nvnMemoryPoolMapVirtual")) {
    /* NVNboolean nvnMemoryPoolMapVirtual(pool, n, NVNmappingRequest[0x28]).
       A virtual pool (flags 0x200) has no storage of its own; each request
       maps pages of a physical pool into it. Web approach: alias the virtual
       pool onto the physical pool's memory (storage + poff - voff), so the
       virtual addresses read and write the same bytes the physical pool's
       address range does — the same one-block model the native runtime uses
       when the mapping is a single contiguous range. */
    uint64_t cnt = a1, rq = a2;
    NvnObj *vp = nvn_obj(a0, O_MEMPOOL, 1);
    int ok = 1;
    for (uint64_t i = 0; i < cnt && i < 64; i++) {
      uint64_t base = rq + i * 0x28;
      uint64_t phys = nx_ld64(c, base);
      int64_t poff = (int64_t)nx_ld64(c, base + 8);
      int64_t voff = (int64_t)nx_ld64(c, base + 0x10);
      uint64_t sz = nx_ld64(c, base + 0x18);
      NvnObj *ph = phys ? nvn_obj(phys, O_MEMPOOL, 0) : NULL;
      if (!phys) continue;   /* unmapping: keep the storage as is */
      if (!ph || !ph->a) { ok = 0; break; }
      uint64_t b = (uint64_t)((int64_t)ph->a + poff - voff);
      if (vp->a && vp->a != b) { ok = 0; break; }   /* true sparse: not supported */
      if (vp) vp->a = b;
    }
    c->x[0] = (uint64_t)ok;
    return 1;
  }
  if (name_is(n, "nvnMemoryPoolBuilderSetFlags")) {
    NvnObj *o = nvn_obj(a0, O_MPB, 1);
    if (o) o->c = a1;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferUpdateUniformBuffer")) {
    /* (cb, buffer address, buffer size, offset, update size, source).
       The update size is a4; a2 only bounds the destination range. */
    uint64_t d = 0, source = 0;
    if (a4) {
      int valid = a3 <= a2 && a4 <= a2 - a3 && a1 <= UINT64_MAX - a3 &&
        tex_guest_addr(a1 + a3, (size_t)a4, &d) && tex_guest_addr(a5, (size_t)a4, &source);
      if (valid) {
        { extern void nx_scan_tagged(Ctx *, uint64_t, uint64_t, const char *);
          nx_scan_tagged(c, source, a4, "nvn-ub-src"); }
        memmove(nx_mem + d, nx_mem + source, (size_t)a4);
        /* NVN update destinations may alias the watched workspace. */
        if (nx_write_trace_enabled) nx_write_trace_span(c, a1 + a3, d, (size_t)a4, 4);
        { extern void nx_scan_tagged(Ctx *, uint64_t, uint64_t, const char *);
          nx_scan_tagged(c, d, a4, "nvn-ub-dst"); }
        inline_update(cb_state(a0), a1, a2, a3, a4, nx_mem + d);
      }
      else {
        static unsigned invalid;
        if (invalid++ < 8)
          fprintf(stderr, "[uniform-update] invalid buffer_va=%#llx buffer_bytes_u64=%llu offset_u64=%llu update_bytes_u64=%llu source_va=%#llx lr=%#llx\n",
                  (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3,
                  (unsigned long long)a4, (unsigned long long)a5, (unsigned long long)c->x[30]);
      }
    }
    c->x[0] = 0; return 1;
  }
  /* NVN state objects are packed bitfields written in place (the layouts are
     the ones the native reference uses in nvn_obj.h). The guest builds every
     draw's state through these helpers before binding the arrays, so leaving
     them as no-ops leaves the arrays zero and draw replay without an
     attribute layout. */
  if (name_is(n, "nvnVertexAttribStateSetDefaults")) {
    nx_st32(c, a0, 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnVertexAttribStateSetFormat")) {
    uint32_t v = nx_ld32(c, a0);
    v = (v & ~0xffu) | ((uint32_t)a1 & 0xffu);
    v = (v & ~(0x7ffffu << 8)) | (((uint32_t)a2 & 0x7ffffu) << 8);
    nx_st32(c, a0, v);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnVertexAttribStateSetStreamIndex")) {
    uint32_t v = nx_ld32(c, a0);
    v = (v & 0x7ffffffu) | (((uint32_t)a1 & 0x1fu) << 27);
    nx_st32(c, a0, v);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnVertexStreamStateSetDefaults")) {
    nx_st64(c, a0, 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnVertexStreamStateSetStride")) {
    nx_st32(c, a0, (uint32_t)a1);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnVertexStreamStateSetDivisor")) {
    nx_st32(c, a0 + 4, (uint32_t)a1);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnBlendStateSetDefaults")) {
    uint64_t v = ((uint64_t)2 << 3) | ((uint64_t)1 << 10) | ((uint64_t)2 << 17) |
                 ((uint64_t)1 << 24) | ((uint64_t)1 << 31) | ((uint64_t)1 << 34);
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnBlendStateSetBlendTarget")) {
    uint64_t v = nx_ld64(c, a0);
    nx_st64(c, a0, (v & ~7ull) | ((uint64_t)a1 & 7u)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnBlendStateSetBlendFunc")) {
    uint64_t v = nx_ld64(c, a0);
    v = (v & ~(0x7full << 3))  | (((uint64_t)a1 & 0x7fu) << 3);
    v = (v & ~(0x7full << 10)) | (((uint64_t)a2 & 0x7fu) << 10);
    v = (v & ~(0x7full << 17)) | (((uint64_t)a3 & 0x7fu) << 17);
    v = (v & ~(0x7full << 24)) | (((uint64_t)a4 & 0x7fu) << 24);
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnBlendStateSetBlendEquation")) {
    uint64_t v = nx_ld64(c, a0);
    v = (v & ~(7ull << 31)) | (((uint64_t)a1 & 7u) << 31);
    v = (v & ~(7ull << 34)) | (((uint64_t)a2 & 7u) << 34);
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnColorStateSetDefaults")) {
    nx_st32(c, a0, (3u << 8) | (8u << 12)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnColorStateSetBlendEnable")) {
    uint32_t v = nx_ld32(c, a0), en = v & 0xffu, i = (uint32_t)a1 & 7u;
    if (a2) en |= 1u << i; else en &= ~(1u << i);
    nx_st32(c, a0, (v & ~0xffu) | en); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnColorStateSetLogicOp")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~(0xfu << 8)) | (((uint32_t)a1 & 0xfu) << 8));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnColorStateSetAlphaTest")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~(0xfu << 12)) | (((uint32_t)a1 & 0xfu) << 12));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnChannelMaskStateSetDefaults")) {
    nx_st32(c, a0, 0xffffffffu); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnChannelMaskStateSetChannelMask")) {
    uint32_t m = (a2 ? 1u : 0u) | (a3 ? 2u : 0u) | (a4 ? 4u : 0u) | (a5 ? 8u : 0u);
    uint32_t i = (uint32_t)a1 & 7u, v = nx_ld32(c, a0);
    v = (v & ~(0xfu << (4 * i))) | (m << (4 * i));
    nx_st32(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetDefaults")) {
    for (int i = 0; i < 10; i++) nx_st8(c, a0 + (uint64_t)i, 0);
    nx_st8(c, a0, 1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetMultisampleEnable")) {
    nx_st8(c, a0, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetSamples")) {
    nx_st8(c, a0 + 1, (uint8_t)a1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetAlphaToCoverageEnable")) {
    nx_st8(c, a0 + 2, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetAlphaToCoverageDither")) {
    nx_st8(c, a0 + 3, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetRasterSamples")) {
    nx_st8(c, a0 + 4, (uint8_t)a1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetCoverageModulationMode")) {
    nx_st8(c, a0 + 5, (uint8_t)a1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetCoverageToColorEnable")) {
    nx_st8(c, a0 + 6, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetCoverageToColorOutput")) {
    nx_st8(c, a0 + 7, (uint8_t)a1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetSampleLocationsEnable")) {
    nx_st8(c, a0 + 8, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetSampleLocationsGridEnable")) {
    nx_st8(c, a0 + 9, a1 ? 1 : 0); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetSampleLocationsGrid")) {
    nx_st8(c, a0 + 9, (uint8_t)a1); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMultisampleStateSetSampleLocations") ||
      name_is(n, "nvnMultisampleStateSetCoverageModulationTable")) {
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnPolygonStateSetDefaults")) {
    nx_st32(c, a0, (1u << 2) | (2u << 3)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnPolygonStateSetCullFace")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~3u) | ((uint32_t)a1 & 3u)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnPolygonStateSetFrontFace")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~4u) | (((uint32_t)a1 & 1u) << 2)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnPolygonStateSetPolygonMode")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~(3u << 3)) | (((uint32_t)a1 & 3u) << 3)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnPolygonStateSetPolygonOffsetEnables")) {
    uint32_t v = nx_ld32(c, a0);
    nx_st32(c, a0, (v & ~(7u << 5)) | (((uint32_t)a1 & 7u) << 5)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetDefaults")) {
    uint64_t v = (1ull << 1) | (2ull << 2) | (8ull << 7) | (8ull << 11) |
                 (1ull << 15) | (1ull << 19) | (1ull << 23) |
                 (1ull << 27) | (1ull << 31) | (1ull << 35);
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetDepthTestEnable")) {
    uint64_t v = nx_ld64(c, a0);
    nx_st64(c, a0, (v & ~1ull) | (a1 ? 1ull : 0ull)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetDepthWriteEnable")) {
    uint64_t v = nx_ld64(c, a0);
    nx_st64(c, a0, (v & ~2ull) | (a1 ? 2ull : 0ull)); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetDepthFunc")) {
    uint64_t v = nx_ld64(c, a0);
    nx_st64(c, a0, (v & ~(0xfull << 2)) | (((uint64_t)a1 & 0xfu) << 2));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetStencilTestEnable")) {
    uint64_t v = nx_ld64(c, a0);
    nx_st64(c, a0, (v & ~(1ull << 6)) | (a1 ? 1ull << 6 : 0ull));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetStencilFunc")) {
    uint64_t v = nx_ld64(c, a0), fn = (uint64_t)a2 & 0xfu;
    if (a1 & 1u) v = (v & ~(0xfull << 7)) | (fn << 7);
    if (a1 & 2u) v = (v & ~(0xfull << 11)) | (fn << 11);
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDepthStencilStateSetStencilOp")) {
    uint64_t v = nx_ld64(c, a0);
    uint64_t fail = (uint64_t)a2 & 0xfu, zfail = (uint64_t)a3 & 0xfu,
             zpass = (uint64_t)a4 & 0xfu;
    if (a1 & 1u) {
      v = (v & ~(0xfull << 15)) | (fail << 15);
      v = (v & ~(0xfull << 19)) | (zfail << 19);
      v = (v & ~(0xfull << 23)) | (zpass << 23);
    }
    if (a1 & 2u) {
      v = (v & ~(0xfull << 27)) | (fail << 27);
      v = (v & ~(0xfull << 31)) | (zfail << 31);
      v = (v & ~(0xfull << 35)) | (zpass << 35);
    }
    nx_st64(c, a0, v); c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindVertexAttribState")) {
    g_va_n = a1 < 16 ? (uint32_t)a1 : 16;
    NvnCbState *s = cb_state(a0);
    s->nva = g_va_n;
    if (a2 && a2 + (uint64_t)g_va_n * 4 <= nx_mem_size)
      memcpy(s->va, nx_mem + nx_g2p(a2, g_va_n * 4, c->pc), g_va_n * 4);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindVertexStreamState")) {
    g_vs_n = a1 < 16 ? (uint32_t)a1 : 16;
    NvnCbState *s = cb_state(a0);
    s->nvs = (uint32_t)g_vs_n;
    if (a2 && a2 + (uint64_t)g_vs_n * 8 <= nx_mem_size)
      memcpy(s->vs, nx_mem + nx_g2p(a2, g_vs_n * 8, c->pc), g_vs_n * 8);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferCopyTextureToTexture")) {
    /* (cb, src, srcView, srcRegion, dst, dstView, dstRegion, flags) */
    uint32_t li = __atomic_fetch_add(&g_tex_copy_seq, 1, __ATOMIC_RELAXED);
    NvnCopyTex *C = &g_tex_copies[li % NVN_WRITE_LOG];
    C->seq = li; C->src = (uint32_t)a1; C->dst = (uint32_t)a4; C->flags = (uint32_t)a7;
    C->sx = C->sy = C->sz = C->sw = C->sh = C->sd = 0;
    C->dx = C->dy = C->dz = 0;
    if (a3) {
      uint64_t p = nx_g2p(a3, 24, c->pc);
      if (p + 24 <= nx_mem_size) {
        int32_t r[6]; memcpy(r, nx_mem + p, sizeof r);
        C->sx = r[0]; C->sy = r[1]; C->sz = r[2]; C->sw = r[3]; C->sh = r[4]; C->sd = r[5];
      }
    }
    if (a6) {
      uint64_t p = nx_g2p(a6, 24, c->pc);
      if (p + 24 <= nx_mem_size) {
        int32_t r[6]; memcpy(r, nx_mem + p, sizeof r);
        C->dx = r[0]; C->dy = r[1]; C->dz = r[2];
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferCopyBufferToTexture")) {
    /* (cb, srcAddress, texture, view, region, flags): the decoder writes a
       linear buffer, the GPU copies it into the (block-linear) texture. The
       replay can apply it with writeTexture against the source bytes. */
    tex_write_record(c, a2, a3, a4, a1, 0, 0, 2);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureWriteTexels") || name_is(n, "nvnTextureWriteTexelsStrided")) {
    uint32_t strided = name_is(n, "nvnTextureWriteTexelsStrided");
    tex_write_record(c, a0, a1, a2, a3,
                     strided ? (int64_t)a4 : 0, strided ? (int64_t)a5 : 0, strided);
    c->x[0] = 0; return 1;
  }
  if (nvn_sampler_specific(c,n)) return 1;
  if (name_is(n, "nvnDeviceGetSeparateSamplerHandle")) {
    c->x[0] = ((uint64_t)a1 & 0xFFFu) << 20; return 1;
  }
  if (name_is(n, "nvnTextureViewSetDefaults") || name_is(n, "nvnTextureViewSetLevels") ||
      name_is(n, "nvnTextureViewSetLayers") || name_is(n, "nvnTextureViewSetFormat") ||
      name_is(n, "nvnTextureViewSetTarget") || name_is(n, "nvnTextureViewSetSwizzle") ||
      name_is(n, "nvnTextureViewSetDepthStencilMode") ||
      name_is(n, "nvnTextureViewGetLevels") || name_is(n, "nvnTextureViewGetLayers") ||
      name_is(n, "nvnTextureViewGetFormat") || name_is(n, "nvnTextureViewGetTarget") ||
      name_is(n, "nvnTextureViewGetSwizzle") || name_is(n, "nvnTextureViewGetDepthStencilMode") ||
      name_is(n, "nvnTextureViewCompare")) {
    uint8_t *v = nx_mem + nx_g2p(a0, 16, c->pc);
    if (name_is(n, "nvnTextureViewSetDefaults")) memset(v, 0, 16);
    else if (name_is(n, "nvnTextureViewSetLevels")) nx_nvn_view_levels(v, (unsigned)a1, (unsigned)a2);
    else if (name_is(n, "nvnTextureViewSetLayers")) nx_nvn_view_layers(v, (unsigned)a1, (unsigned)a2);
    else if (name_is(n, "nvnTextureViewSetFormat")) { v[0] |= 4; nx_nvn_view_u16(v, 4, (uint16_t)a1); }
    else if (name_is(n, "nvnTextureViewSetTarget")) { v[0] |= 8; v[1] = (uint8_t)a1; }
    else if (name_is(n, "nvnTextureViewSetDepthStencilMode")) {
      v[0] = (v[0] & 0x3fu) | 32u | (((uint8_t)a1 & 3u) << 6);
    }
    else if (name_is(n, "nvnTextureViewSetSwizzle")) {
      v[0] |= 16; v[10] = (uint8_t)a1; v[11] = (uint8_t)a2; v[12] = (uint8_t)a3; v[13] = (uint8_t)a4;
    } else if (name_is(n, "nvnTextureViewCompare")) {
      c->x[0] = nx_nvn_view_equal(v, nx_mem + nx_g2p(a1, 16, c->pc)); return 1;
    } else if (name_is(n, "nvnTextureViewGetFormat") || name_is(n, "nvnTextureViewGetTarget") ||
               name_is(n, "nvnTextureViewGetDepthStencilMode")) {
      int format = name_is(n, "nvnTextureViewGetFormat");
      int target = name_is(n, "nvnTextureViewGetTarget");
      if (a1) nx_st32(c, a1, format ? nx_nvn_view_read16(v, 4) : target ? v[1] : v[0] >> 6);
      c->x[0] = (v[0] & (format ? 4 : target ? 8 : 32)) != 0; return 1;
    } else if (name_is(n, "nvnTextureViewGetSwizzle")) {
      for (unsigned i = 0; i < 4; i++) if (c->x[1 + i]) nx_st32(c, c->x[1 + i], v[10 + i]);
      c->x[0] = (v[0] & 16) != 0; return 1;
    } else {
      int levels = name_is(n, "nvnTextureViewGetLevels");
      if (a1) nx_st32(c, a1, levels ? v[2] : nx_nvn_view_read16(v, 6));
      if (a2) nx_st32(c, a2, levels ? v[3] : nx_nvn_view_read16(v, 8));
      c->x[0] = (v[0] & (levels ? 1 : 2)) != 0; return 1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetDefaults")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    if (o) {
      uint64_t k = o->key;
      memset(o, 0, sizeof *o);
      o->key = k; o->kind = O_TEXB;
      o->i0 = o->i1 = o->i2 = 1; o->i3 = 1; o->i5 = 1;
      o->e = 0x5432ull;                 /* RGBA swizzle, the NVN default */
    }
    NvnTexState *st = tex_state(c, a0, 1);
    if (st) {
      memset(st, 0, sizeof *st);
      st->magic = NX_TXB_MAGIC;
      st->width = st->height = st->depth = 1;
      ts_set_levels(st, 1); ts_set_samples(st, 1); ts_set_swz(st, 0x5432);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetFlags")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) o->i6 = (int32_t)a1;
    NvnTexState *st = tex_state(c, a0, 1); if (st) st->flags = (uint32_t)a1;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetStride")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    if (o) o->e = (o->e & 0xFFFFFFFFull) | ((uint64_t)(uint32_t)a1 << 32);
    NvnTexState *st = tex_state(c, a0, 1); if (st) st->stride = (uint32_t)a1;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSwizzle")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    uint32_t sw = ((uint32_t)a1 & 15) | (((uint32_t)a2 & 15) << 4) |
                  (((uint32_t)a3 & 15) << 8) | (((uint32_t)a4 & 15) << 12);
    if (o) o->e = (o->e & ~0xFFFFull) | sw;
    NvnTexState *st = tex_state(c, a0, 1); if (st) ts_set_swz(st, sw);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetPackagedTextureLayout")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    uint8_t b0 = 0;
    if (a1) { uint64_t p = nx_g2p(a1, 1, c->pc); if (p < nx_mem_size) b0 = nx_mem[p]; }
    if (o) o->i7 = (int32_t)b0 + 1;         /* 0 = automatic */
    NvnTexState *st = tex_state(c, a0, 1); if (st) ts_set_pkg(st, (uint32_t)b0 + 1);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnDeviceGetTextureHandle")) {
    /* id | sampler << 20: the NVN 53 encoding the replay decodes. */
    c->x[0] = ((uint64_t)a1 & 0xFFFFFu) | (((uint64_t)a2 & 0xFFFu) << 20); return 1;
  }
  if (name_is(n, "nvnDeviceGetTexelFetchHandle") || name_is(n, "nvnDeviceGetImageHandle")) {
    c->x[0] = (uint64_t)a1 & 0xFFFFFu; return 1;
  }
  if (name_is(n, "nvnTexturePoolInitialize")) { c->x[0] = 1; return 1; }
  if (name_is(n, "nvnTexturePoolRegisterTexture") || name_is(n, "nvnTexturePoolRegisterImage")) {
    uint64_t id = a1, tp = a2, vv = a3;
    if (id < NVN_TEX_MAX) {
      NvnTexReg *r = &g_tex_reg[id];
      memset(r, 0, sizeof *r);
      r->tex = tp;
      uint32_t vw[24] = {0};
      nx_nvn_view_words(vv ? nx_mem + nx_g2p(vv, 16, c->pc) : NULL, vw);
      r->v_base_level = vw[15]; r->v_levels = vw[16]; r->v_min_layer = vw[17]; r->v_layers = vw[18];
      r->v_format = vw[19]; r->v_target = vw[20]; r->v_swizzle = vw[21];
      {   /* Snapshot the descriptor now: the object may be reused later. */
        NvnTexState *ts = tex_state(c, tp, 0);
        if (ts && ts->magic == NX_TXT_MAGIC) {
          r->fmt = ts->format; r->tgt = ts_target(ts);
          r->w = ts->width; r->h = ts->height; r->d = ts->depth;
          r->levels = ts_levels(ts); r->samples = ts_samples(ts); r->flags = ts->flags;
          r->stride = ts->stride; r->pkg = ts_pkg(ts); r->swz = ts_swz(ts);
          r->pool = ts->pool; r->off = ts->off;
          r->has_state = 1;
        } else {
          NvnObj *t = nvn_obj(tp, O_TEXTURE, 0);
          if (t && t->d && t->i0 > 0 && t->i1 > 0) {
            r->fmt = (uint32_t)t->d; r->tgt = (uint32_t)t->i4;
            r->w = (uint32_t)t->i0; r->h = (uint32_t)t->i1; r->d = (uint32_t)t->i2;
            r->levels = (uint32_t)t->i3; r->samples = (uint32_t)t->i5; r->flags = (uint32_t)t->i6;
            r->stride = (uint32_t)(t->e >> 32); r->pkg = (uint32_t)t->i7;
            r->swz = (uint32_t)(t->e & 0xffffu);
            r->pool = t->a; r->off = t->b;
            r->has_state = 1;
          }
        }
      }
      {
        uint32_t li = __atomic_fetch_add(&g_tex_log_seq, 1, __ATOMIC_RELAXED);
        NvnTexLog *L = &g_tex_log[li % NVN_TEX_LOG];
        L->seq = li; L->id = (uint32_t)id; L->has = r->has_state;
        L->fmt = r->fmt; L->w = r->w; L->h = r->h; L->tgt = r->tgt; L->levels = r->levels;
        L->tex = tp; L->pool = r->pool; L->off = r->off; L->storage = 0;
        L->view_fmt = r->v_format; L->view_tgt = r->v_target;
        if (id < 4096) {
          NvnObj *pool = r->pool ? nvn_obj(r->pool, O_MEMPOOL, 0) : NULL;
          uint32_t si = __atomic_fetch_add(&g_tex_small_seq, 1, __ATOMIC_RELAXED);
          NvnTexLog *S = &g_tex_small[si % NVN_TEX_LOG];
          *S = *L;
          S->seq = si;
          S->storage = (pool && pool->a) ? pool->a + r->off : 0;
        }
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetStorage") || name_is(n, "nvnTextureBuilderSetMemoryPool")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    if (o) { o->a = a1; o->b = a2; }
    NvnTexState *st = tex_state(c, a0, 1);
    if (st) {
      st->pool = (uint32_t)a1; st->off = (uint32_t)a2;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize1D")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = 1; o->i2 = 1; }
    NvnTexState *st = tex_state(c, a0, 1); if (st) { st->width = (uint32_t)a1; st->height = st->depth = 1; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize2D")) {
    if (!a1 || !a2) {
      static unsigned zero_sizes;
      if (zero_sizes++ < 16)
        fprintf(stderr, "[nvn-size] SetSize2D builder_va=%#llx w=%u h=%u lr=%#llx tid=%u\n",
                (unsigned long long)a0, (unsigned)a1, (unsigned)a2,
                (unsigned long long)c->x[30], nx_host_tid());
    }
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = (int32_t)a2; o->i2 = 1; }
    NvnTexState *st = tex_state(c, a0, 1); if (st) { st->width = (uint32_t)a1; st->height = (uint32_t)a2; st->depth = 1; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize3D")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = (int32_t)a2; o->i2 = (int32_t)a3; }
    NvnTexState *st = tex_state(c, a0, 1); if (st) { st->width = (uint32_t)a1; st->height = (uint32_t)a2; st->depth = (uint32_t)a3; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetWidth") || name_is(n, "nvnTextureBuilderSetHeight") ||
      name_is(n, "nvnTextureBuilderSetDepth") || name_is(n, "nvnTextureBuilderSetLevels") ||
      name_is(n, "nvnTextureBuilderSetSamples") || name_is(n, "nvnTextureBuilderSetFormat") ||
      name_is(n, "nvnTextureBuilderSetTarget")) {
    if (!a1 && (name_is(n, "nvnTextureBuilderSetWidth") || name_is(n, "nvnTextureBuilderSetHeight"))) {
      static unsigned zero_dimensions;
      if (zero_dimensions++ < 16)
        fprintf(stderr, "[nvn-size] %s builder_va=%#llx value=0 lr=%#llx tid=%u\n",
                n, (unsigned long long)a0, (unsigned long long)c->x[30], nx_host_tid());
    }
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    NvnTexState *st = tex_state(c, a0, 1);
    if (o) {
      if (name_is(n, "nvnTextureBuilderSetWidth")) o->i0 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetHeight")) o->i1 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetDepth")) o->i2 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetLevels")) o->i3 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetSamples")) o->i5 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetTarget")) o->i4 = (int32_t)a1;
      else o->d = (uint64_t)(uint32_t)a1;   /* format */
    }
    if (st) {
      if (name_is(n, "nvnTextureBuilderSetWidth")) st->width = (uint32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetHeight")) st->height = (uint32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetDepth")) st->depth = (uint32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetLevels")) ts_set_levels(st, (uint32_t)a1);
      else if (name_is(n, "nvnTextureBuilderSetSamples")) ts_set_samples(st, (uint32_t)a1);
      else if (name_is(n, "nvnTextureBuilderSetTarget")) ts_set_target(st, (uint32_t)a1);
      else st->format = (uint32_t)a1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderGetStorageSize")) {
    c->x[0] = tex_storage_layout(c, a0, O_TEXB).size; return 1;
  }
  if (name_is(n, "nvnTextureBuilderGetStorageAlignment")) {
    c->x[0] = tex_storage_layout(c, a0, O_TEXB).align; return 1;
  }
  if (name_is(n, "nvnTextureInitialize")) {
    NvnObj *b = nvn_obj(a1, O_TEXB, 0), *o = nvn_obj(a0, O_TEXTURE, 1);
    if (o) { if (b) *o = *b, o->kind = O_TEXTURE, o->key = a0; else memset(o, 0, sizeof *o), o->key = a0, o->kind = O_TEXTURE; }
    /* The copy-safe path: builder state from the guest object, mirrored into
       the texture object the guest will hand to the pool. */
    NvnTexState *bs = tex_state(c, a1, 0);
    NvnTexState *ts = tex_state(c, a0, 1);
    NvnTexState pre = ts ? *ts : (NvnTexState){0};   /* state before Initialize */
    if (bs && ts && bs != ts) {
      memcpy(ts, bs, sizeof *ts);
      ts->magic = NX_TXT_MAGIC;
    } else if (ts) {
      ts->magic = NX_TXT_MAGIC;
    }
    if (!bs) {   /* builder state absent: record what the texture memory held */
      uint32_t li = __atomic_fetch_add(&g_init_log_seq, 1, __ATOMIC_RELAXED);
      NvnInitLog *L = &g_init_log[li % NVN_INIT_LOG];
      L->seq = li; L->status = 3;
      L->fmt = pre.format; L->w = pre.width; L->h = pre.height; L->d = pre.depth;
      L->tgt = ts_target(&pre); L->lv = ts_levels(&pre);
      L->pool = pre.pool; L->pool_hi = 0; L->off = pre.off; L->off_hi = 0;
      L->tex = (uint32_t)a0; L->tex_hi = (uint32_t)(a0 >> 32);
      L->builder = (uint32_t)a1; L->builder_hi = (uint32_t)(a1 >> 32);
    }
    if (bs && ts) {
      if (o) {   /* keep the host mirror in step for the getters */
        o->d = bs->format; o->i4 = (int32_t)ts_target(bs);
        o->i0 = (int32_t)bs->width; o->i1 = (int32_t)bs->height; o->i2 = (int32_t)bs->depth;
        o->i3 = (int32_t)ts_levels(bs); o->i5 = (int32_t)ts_samples(bs); o->i6 = (int32_t)bs->flags;
        o->i7 = (int32_t)ts_pkg(bs);
        o->e = (uint64_t)ts_swz(bs) | ((uint64_t)bs->stride << 32);
        o->a = bs->pool; o->b = bs->off;
      }
      if (!bs->format || !bs->width || !bs->height) {
        g_tex_init_nodims++;
        static unsigned zero_inits;
        if (zero_inits++ < 12)
          fprintf(stderr, "[nvn-size] Initialize tex_va=%#llx builder_va=%#llx fmt=%#x w=%u h=%u pool_va=%#x off=%#x lr=%#llx tid=%u\n",
                  (unsigned long long)a0, (unsigned long long)a1, bs->format,
                  bs->width, bs->height, bs->pool, bs->off,
                  (unsigned long long)c->x[30], nx_host_tid());
      } else g_tex_init_ok++;
      {
        uint32_t li = __atomic_fetch_add(&g_init_log_seq, 1, __ATOMIC_RELAXED);
        NvnInitLog *L = &g_init_log[li % NVN_INIT_LOG];
        L->seq = li;
        L->status = (!bs->format || !bs->width || !bs->height) ? 2 : 1;
        L->fmt = bs->format; L->w = bs->width; L->h = bs->height; L->d = bs->depth;
        L->tgt = ts_target(bs); L->lv = ts_levels(bs);
        L->pool = (uint32_t)bs->pool; L->pool_hi = (uint32_t)(bs->pool >> 32);
        L->off = (uint32_t)bs->off; L->off_hi = (uint32_t)(bs->off >> 32);
        L->tex = (uint32_t)a0; L->tex_hi = (uint32_t)(a0 >> 32);
        L->builder = (uint32_t)a1; L->builder_hi = (uint32_t)(a1 >> 32);
      }
    } else if (!b && !bs) {
      g_tex_init_missing++;
    }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnTextureGetWidth")) { NvnTexState *s = tex_state(c, a0, 0); NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = s ? s->width : (o ? (uint64_t)(uint32_t)o->i0 : 0); return 1; }
  if (name_is(n, "nvnTextureGetHeight")) { NvnTexState *s = tex_state(c, a0, 0); NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = s ? s->height : (o ? (uint64_t)(uint32_t)o->i1 : 0); return 1; }
  if (name_is(n, "nvnTextureGetDepth")) { NvnTexState *s = tex_state(c, a0, 0); NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = s ? s->depth : (o ? (uint64_t)(uint32_t)o->i2 : 0); return 1; }
  if (name_is(n, "nvnTextureGetStorageSize")) {
    c->x[0] = tex_storage_layout(c, a0, O_TEXTURE).size; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetDefaults")) {
    NvnWinBuilderState *b = win_builder_state(c, a0, 1);
    if (b) { memset(b, 0, sizeof *b); b->magic = NX_WIN_BUILDER_MAGIC; b->interval = 1; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetNativeWindow") || name_is(n, "nvnWindowBuilderSetPresentInterval")) {
    NvnWinBuilderState *b = win_builder_state(c, a0, 1);
    if (b) {
      if (name_is(n, "nvnWindowBuilderSetNativeWindow")) b->native = a1;
      else b->interval = (int32_t)a1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetTextures")) {
    NvnWinBuilderState *b = win_builder_state(c, a0, 1);
    if (b) {
      int32_t count = (int32_t)a1;
      b->count = count < 0 ? 0 : count > 4 ? 4 : (uint32_t)count;
      memset(b->texture, 0, sizeof b->texture);
      for (unsigned i = 0; i < b->count; i++) b->texture[i] = nx_ld64(c, a2 + 8 * i);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowBuilderGetNativeWindow") || name_is(n, "nvnWindowBuilderGetPresentInterval") ||
      name_is(n, "nvnWindowBuilderGetNumTextures") || name_is(n, "nvnWindowBuilderGetTexture")) {
    NvnWinBuilderState *b = win_builder_state(c, a0, 0);
    c->x[0] = !b ? 0 : name_is(n, "nvnWindowBuilderGetNativeWindow") ? b->native :
      name_is(n, "nvnWindowBuilderGetPresentInterval") ? (uint32_t)b->interval :
      name_is(n, "nvnWindowBuilderGetTexture") ? (a1 < b->count ? b->texture[a1] : 0) : b->count;
    return 1;
  }
  if (name_is(n, "nvnWindowInitialize")) {
    NvnWinBuilderState *b = win_builder_state(c, a1, 0);
    NvnWinState state = {0};
    if (!b || !b->count) { c->x[0] = 0; return 1; }
    state.builder = *b; state.builder.magic = NX_WINDOW_MAGIC;
    for (unsigned i = 0; i < b->count; i++) {
      state.snapshot[i] = tex_snap_intern_ptr(b->texture[i]);
      if (!state.snapshot[i]) { c->x[0] = 0; return 1; }
    }
    memcpy(nx_mem + nx_g2p(a0, sizeof state, c->pc), &state, sizeof state);
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnWindowGetNativeWindow") || name_is(n, "nvnWindowGetPresentInterval") ||
      name_is(n, "nvnWindowGetNumTextures") || name_is(n, "nvnWindowSetPresentInterval")) {
    NvnWinState *w = win_state(c, a0);
    if (name_is(n, "nvnWindowSetPresentInterval")) {
      if (w) w->builder.interval = (int32_t)a1;
      c->x[0] = 0;
    } else c->x[0] = !w ? 0 : name_is(n, "nvnWindowGetNativeWindow") ? w->builder.native :
      name_is(n, "nvnWindowGetPresentInterval") ? (uint32_t)w->builder.interval : w->builder.count;
    return 1;
  }
  if (name_is(n, "nvnWindowSetCrop") || name_is(n, "nvnWindowGetCrop")) {
    window_crop(c, win_state(c, a0), name_is(n, "nvnWindowSetCrop"));
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowFinalize")) {
    NvnWinState *w = win_state(c, a0); if (w) memset(w, 0, sizeof *w);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnQueueBuilderSetCommandMemorySize") || name_is(n, "nvnQueueBuilderSetComputeMemorySize") ||
      name_is(n, "nvnQueueBuilderSetControlMemorySize") || name_is(n, "nvnQueueBuilderSetCommandFlushThreshold")) {
    NvnObj *o = nvn_obj(a0, O_QUEB, 1);
    if (o) {
      if (name_has(n, "CommandMemorySize")) o->a = a1;
      else if (name_has(n, "ComputeMemorySize")) o->b = a1;
      else if (name_has(n, "ControlMemorySize")) o->c = a1;
      else o->d = a1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnQueueBuilderGetQueueMemorySize")) {
    NvnObj *o = nvn_obj(a0, O_QUEB, 0);
    c->x[0] = o ? ((o->a ? o->a : 0x400000) + o->b + o->c + 0x100000) : 0x500000;
    return 1;
  }
  if (name_is(n, "nvnQueueBuilderSetQueueMemory")) {
    NvnObj *o = nvn_obj(a0, O_QUEB, 1); if (o) { o->a = a1; o->b = a2; } c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnQueueInitialize")) {
    NvnObj *b = nvn_obj(a1, O_QUEB, 0), *o = nvn_obj(a0, O_QUEUE, 1);
    if (o) { if (b) *o = *b; o->kind = O_QUEUE; o->key = a0; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnCommandBufferInitialize")) {
    nvn_obj(a0, O_CMDBUF, 1); cb_forget(a0); cb_state(a0);
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnCommandBufferFinalize")) { cb_forget(a0); c->x[0] = 0; return 1; }
  if (name_is(n, "nvnCommandBufferAddCommandMemory") || name_is(n, "nvnCommandBufferAddControlMemory")) {
    NvnObj *o = nvn_obj(a0, O_CMDBUF, 1);
    if (o) { o->a = a1; o->b = a2; o->c = a3; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnSyncInitialize")) { nvn_obj(a0, O_SYNC, 1); c->x[0] = 1; return 1; }
  if (name_is(n, "nvnSyncSetEventValue")) { NvnObj *o = nvn_obj(a0, O_SYNC, 1); if (o) o->a = a1; c->x[0] = 0; return 1; }
  if (name_is(n, "nvnQueueFenceSync")) {
    /* nvnQueueFenceSync(queue, sync): the queue has already executed every
       submitted command synchronously, so the fence is complete on return. */
    NvnObj *o = nvn_obj(a1, O_SYNC, 1);
    if (o) { o->a = ++g_sync_value; o->i0 = 1; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnSyncWait")) {
    NvnObj *o = nvn_obj(a0, O_SYNC, 0);
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnSyncGetValue")) {
    NvnObj *o = nvn_obj(a0, O_SYNC, 0);
    c->x[0] = o ? o->a : 0; return 1;
  }
  if (name_is(n, "nvnDeviceGetTimestampInNanoseconds")) {
    /* Monotonic guest-visible GPU timestamps from the host counter (19.2 MHz). */
    c->x[0] = (nx_read_counter() * 1250ull) / 24ull; return 1;
  }
  if (name_is(n, "nvnEventInitialize")) { nvn_obj(a0, O_EVENT, 1); c->x[0] = 1; return 1; }
  if (name_is(n, "nvnEventSetValue")) { NvnObj *o = nvn_obj(a0, O_EVENT, 1); if (o) o->a = a1; c->x[0] = 0; return 1; }
  if (name_is(n, "nvnEventGetValue")) { NvnObj *o = nvn_obj(a0, O_EVENT, 0); c->x[0] = o ? (uint32_t)o->a : 0; return 1; }
  if (name_is(n, "nvnProgramSetShadersExt") || name_is(n, "nvnProgramSetShaders")) {
    /* Record each stage's shader key, so the host can look up the prebuilt
       WGSL variant for the program (Phase C2). NVNshaderData is
       {NVNbufferAddress data; const void *control}; the Ext form appends a
       reserved word, making the stride 0x18. */
    int cnt = (int)a1;
    unsigned stride = name_is(n, "nvnProgramSetShadersExt") ? 24u : 16u;
    if (cnt >= 0 && cnt <= 6 && a2 + (uint64_t)cnt * stride <= nx_mem_size) {
      for (int i = 0; i < cnt; i++) {
        uint64_t p = nx_g2p(a2 + (uint64_t)i * stride, stride, c->pc);
        nvn_record_shader_key(c, a0, i,
                              *(uint64_t *)(nx_mem + p + 8),   /* control */
                              *(uint64_t *)(nx_mem + p));      /* data */
      }
    }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindProgram")) {
    cb_state(a0)->prog = a1;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindVertexBuffer")) {
    NvnCbState *s = cb_state(a0);
    if (a1 < NVN_STREAMS) {
      s->vb_addr[a1] = a2; s->vb_size[a1] = a3;
      if (s->nvb < a1 + 1) s->nvb = (uint32_t)a1 + 1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindVertexBuffers")) {
    /* (cb, first, count, const NVNbufferRange *ranges): {address, size} pairs. */
    NvnCbState *s = cb_state(a0);
    for (uint64_t i = 0; i < a2 && a1 + i < NVN_STREAMS; i++) {
      uint64_t r = a3 + i * 16;
      if (r + 16 > nx_mem_size) break;
      uint64_t p = nx_g2p(r, 16, c->pc);
      uint64_t addr, sz;
      memcpy(&addr, nx_mem + p, 8);
      memcpy(&sz, nx_mem + p + 8, 8);
      s->vb_addr[a1 + i] = addr; s->vb_size[a1 + i] = sz;
      if (s->nvb < a1 + i + 1) s->nvb = (uint32_t)(a1 + i + 1);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindUniformBuffer")) {
    if (a1 < NVN_STAGES && a2 < NVN_UB_PER_STAGE) {
      NvnCbState *s = cb_state(a0);
      s->ub_addr[a1][a2] = a3; s->ub_size[a1][a2] = a4;
      static uint32_t ubd_seen[NVN_STAGES][NVN_UB_PER_STAGE];
      if (s->prog == 0x9892a128ull && !ubd_seen[a1][a2]) {
        ubd_seen[a1][a2] = 1;
        fprintf(stderr, "[ubd] one stage=%llu idx=%llu addr=%#llx size=%#llx cb=%#llx\n",
                (unsigned long long)a1, (unsigned long long)a2,
                (unsigned long long)a3, (unsigned long long)a4, (unsigned long long)a0);
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindUniformBuffers")) {
    /* (cb, stage, first, count, const NVNbufferRange *ranges). */
    NvnCbState *s = cb_state(a0);
    for (uint64_t i = 0; i < a3; i++) {
      uint64_t idx = a2 + i;
      uint64_t r = a4 + i * 16;
      if (idx >= NVN_UB_PER_STAGE) break;
      if (r + 16 > nx_mem_size) break;
      uint64_t p = nx_g2p(r, 16, c->pc);
      uint64_t addr, sz;
      memcpy(&addr, nx_mem + p, 8);
      memcpy(&sz, nx_mem + p + 8, 8);
      if (a1 < NVN_STAGES) {
        s->ub_addr[a1][idx] = addr; s->ub_size[a1][idx] = sz;
        static uint32_t ubdm_seen[NVN_STAGES][NVN_UB_PER_STAGE];
        if (s->prog == 0x9892a128ull && !ubdm_seen[a1][idx]) {
          ubdm_seen[a1][idx] = 1;
          fprintf(stderr, "[ubd] many stage=%llu idx=%llu addr=%#llx size=%#llx cb=%#llx\n",
                  (unsigned long long)a1, (unsigned long long)idx,
                  (unsigned long long)addr, (unsigned long long)sz, (unsigned long long)a0);
        }
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindStorageBuffer")) {
    /* (cb, stage, index, address, size) */
    if (a1 == 5 && a2 < NVN_SBUF_PER_STAGE) {
      NvnCbState *s = cb_state(a0);
      s->sbuf_addr[a2] = a3; s->sbuf_size[a2] = a4;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindStorageBuffers")) {
    /* (cb, stage, first, count, const NVNbufferRange *ranges) */
    NvnCbState *s = cb_state(a0);
    for (uint64_t i = 0; i < a3; i++) {
      uint64_t idx = a2 + i;
      if (idx >= NVN_SBUF_PER_STAGE) break;
      uint64_t r = a4 + i * 16;
      if (r + 16 > nx_mem_size) break;
      uint64_t p = nx_g2p(r, 16, c->pc);
      uint64_t addr = 0, sz = 0;
      memcpy(&addr, nx_mem + p, 8); memcpy(&sz, nx_mem + p + 8, 8);
      if (a1 == 5) { s->sbuf_addr[idx] = addr; s->sbuf_size[idx] = sz; }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindImage")) {
    /* (cb, stage, index, imageHandle) */
    if (a1 == 5 && a2 < NVN_IMG_PER_STAGE) {
      NvnCbState *s = cb_state(a0);
      s->img[a2] = a3;
      s->imgsnap[a2] = a3 ? tex_snap_intern((uint32_t)(a3 & 0xFFFFFu)) : 0;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindImages")) {
    /* (cb, stage, first, count, const NVNimageHandle *handles) */
    NvnCbState *s = cb_state(a0);
    for (uint64_t i = 0; i < a3; i++) {
      uint64_t idx = a2 + i;
      if (idx >= NVN_IMG_PER_STAGE) break;
      uint64_t h = 0;
      if (a4 + i * 8 + 8 > nx_mem_size) break;
      memcpy(&h, nx_mem + nx_g2p(a4 + i * 8, 8, c->pc), 8);
      if (a1 == 5) {
        s->img[idx] = h;
        s->imgsnap[idx] = h ? tex_snap_intern((uint32_t)(h & 0xFFFFFu)) : 0;
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDispatchCompute")) {
    /* (cb, groupCountX, groupCountY, groupCountZ) */
    nvn_capture_dispatch(cb_state(a0), (uint32_t)a1, (uint32_t)a2, (uint32_t)a3);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDispatchComputeIndirect")) {
    uint64_t host = 0, groups[3] = {0, 0, 0};
    if (a1 && tex_guest_addr(a1, 12, &host)) memcpy(groups, nx_mem + host, 12);
    nvn_capture_dispatch(cb_state(a0), (uint32_t)groups[0], (uint32_t)groups[1], (uint32_t)groups[2]);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindTexture")) {
    if (a1 < NVN_STAGES && a2 < NVN_TEX_PER_STAGE) {
      cb_state(a0)->tex[a1][a2] = a3;
      cb_state(a0)->texsnap[a1][a2] =
          a3 ? tex_snap_intern((uint32_t)(a3 & 0xFFFFFu)) : 0;
    }
    g_tex_binds++;
    if (a3) g_tex_bind_nz++;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferBindTextures")) {
    /* (cb, stage, first, count, const NVNtextureHandle *handles). */
    NvnCbState *s = cb_state(a0);
    for (uint64_t i = 0; i < a3; i++) {
      uint64_t idx = a2 + i, h = 0;
      if (idx >= NVN_TEX_PER_STAGE) break;
      if (a4 + i * 8 + 8 > nx_mem_size) break;
      memcpy(&h, nx_mem + nx_g2p(a4 + i * 8, 8, c->pc), 8);
      if (a1 < NVN_STAGES) {
        s->tex[a1][idx] = h;
        s->texsnap[a1][idx] = h ? tex_snap_intern((uint32_t)(h & 0xFFFFFu)) : 0;
      }
      g_tex_binds++;
      if (h) g_tex_bind_nz++;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferSetViewport") || name_is(n, "nvnCommandBufferSetViewports")) {
    NvnCbState *s = cb_state(a0);
    if (name_is(n, "nvnCommandBufferSetViewport")) {
      s->vp[0] = (float)(int32_t)a1; s->vp[1] = (float)(int32_t)a2;
      s->vp[2] = (float)(int32_t)a3; s->vp[3] = (float)(int32_t)a4;
    } else if (a3 && a2 && a2 <= 16 && a3 + a2 * 16 <= nx_mem_size) {
      uint64_t p = nx_g2p(a3, (size_t)(a2 * 16), c->pc);
      memcpy(s->vp, nx_mem + p, 16);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferSetScissor")) {
    NvnCbState *s = cb_state(a0);
    s->sc[0] = (int32_t)a1; s->sc[1] = (int32_t)a2;
    s->sc[2] = (int32_t)a3; s->sc[3] = (int32_t)a4;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferSetScissors")) {
    NvnCbState *s = cb_state(a0);
    if (a3 && a2 >= 1 && a2 <= 16 && a3 + a2 * 16 <= nx_mem_size) {
      uint64_t p = nx_g2p(a3, (size_t)(a2 * 16), c->pc);
      memcpy(s->sc, nx_mem + p, 16);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferSetDepthRange")) {
    NvnCbState *s = cb_state(a0);
    float nz, fz;
    memcpy(&nz, &a1, 4); memcpy(&fz, &a2, 4);
    s->dr[0] = nz; s->dr[1] = fz;
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferSetRenderTargets")) {
    /* (cb, n, const NVNtexture *const *color, views, const NVNtexture *depth,
       depth view). Preserve each view at recording time, including when all
       MRT attachments are faces/mips of the same texture object. */
    NvnCbState *s = cb_state(a0);
    uint64_t n = a1;
    s->ncolor = n < NVN_RT_COLOR ? (uint32_t)n : NVN_RT_COLOR;
    for (uint64_t i = 0; i < s->ncolor; i++) {
      uint64_t h = 0;
      if (a2 && a2 + i * 8 + 8 <= nx_mem_size)
        memcpy(&h, nx_mem + nx_g2p(a2 + i * 8, 8, c->pc), 8);
      s->color[i] = h;
      uint64_t view = a3 ? nx_ld64(c, a3 + i * 8) : 0;
      s->rtsnap[i] = h ? tex_snap_intern_view(c, h, view) : 0;
    }
    s->depth = a4;
    s->depthsnap = a4 ? tex_snap_intern_view(c, a4, a5) : 0;
    { /* TEMP DEBUG: is the window's 1280x720 composite bound as a target? */
      static unsigned rtl;
      if (rtl < 200 && nx_ld32(c, 0x3c9f420ull) >= 10) {
        for (uint64_t i = 0; i < s->ncolor; i++) {
          uint32_t w2[24];
          if (s->rtsnap[i] && tex_snap_read(s->rtsnap[i], w2) &&
              (w2[0] | (uint64_t)w2[1] << 32) == 0x9d36ae00ull) s->watch44 = 6;
        }
        for (uint64_t i = 0; i < s->ncolor && rtl < 24; i++) {
          uint32_t w[24];
          if (!s->rtsnap[i] || !tex_snap_read(s->rtsnap[i], w)) continue;
          uint64_t g = w[0] | (uint64_t)w[1] << 32;
          if (g != 0x9d36ae00ull) continue;
          rtl++;
          fprintf(stderr, "[rtb] slot=%llu serial=%u guest=%#llx %ux%u fmt=%#x st=%u cb=%#llx\n",
                  (unsigned long long)i, s->rtsnap[i], (unsigned long long)g,
                  w[6], w[7], w[4], (unsigned)nx_ld32(c, 0x3c9f420ull),
                  (unsigned long long)a0);
        }
      }
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferClearColor") || name_is(n, "nvnCommandBufferClearColori") ||
      name_is(n, "nvnCommandBufferClearColorui")) {
    { /* TEMP DEBUG: clear right after binding the composite */
      NvnCbState *cs = cb_state(a0);
      if (cs->watch44) {
        cs->watch44--;
        fprintf(stderr, "[w44] clear mask=%#llx rt0=%u cb=%#llx left=%u\n",
                (unsigned long long)a1, cs->rtsnap[0],
                (unsigned long long)a0, cs->watch44);
      }
    }
    if (a2 > 0x1000 && a2 + 16 <= nx_mem_size) {
      uint64_t p = nx_g2p(a2, 16, c->pc);
      if (name_has(n, "Colori")) {
        int32_t v[4]; memcpy(v, nx_mem + p, 16);
        for (int i = 0; i < 4; i++) g_last_clear[i] = (float)v[i];
      } else if (name_has(n, "Colorui")) {
        uint32_t v[4]; memcpy(v, nx_mem + p, 16);
        for (int i = 0; i < 4; i++) g_last_clear[i] = (float)v[i];
      } else {
        memcpy(g_last_clear, nx_mem + p, 16);
      }
      g_last_clear_mask = a3;
      g_have_clear = 1;
      nvn_capture_color_clear(cb_state(a0), (uint32_t)a1, g_last_clear, (uint32_t)a3);
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDrawArrays")) {
    nvn_capture_draw(cb_state(a0), 0, (uint32_t)a1, 0, (uint32_t)a3, 1,
                     (uint32_t)a2, 0);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDrawArraysInstanced")) {
    nvn_capture_draw(cb_state(a0), 0, (uint32_t)a1, 0, (uint32_t)a3, (uint32_t)a5,
                     (uint32_t)a2, 0);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDrawElementsBaseVertex")) {
    /* (cb, primitive, indexType, count, indexBuffer, baseVertex) */
    nvn_capture_draw(cb_state(a0), 1, (uint32_t)a1, (uint32_t)a2,
                     (uint32_t)a3, 1, (uint32_t)a5, a4);
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnCommandBufferDrawElements") ||
      name_is(n, "nvnCommandBufferDrawElementsInstanced")) {
    /* (cb, primitive, indexType, count, indexBuffer, baseVertex,
       baseInstance, instances) for the Instanced form. */
    int instanced = name_is(n, "nvnCommandBufferDrawElementsInstanced");
    uint32_t inst = instanced ? (uint32_t)a7 : 1u;
    uint32_t base_vertex = instanced ? (uint32_t)a5 : 0u;
    nvn_capture_draw(cb_state(a0), 1, (uint32_t)a1, (uint32_t)a2,
                     (uint32_t)a3, inst, base_vertex, a4);
    c->x[0] = 0; return 1;
  }
  return 0;
}

int nx_nvn_call(Ctx *c, uint64_t a) {
  if (a < NVN_ENTRY_BASE || a >= NVN_ENTRY_BASE + (uint64_t)g_proc_count * NVN_ENTRY_STRIDE ||
      (a - NVN_ENTRY_BASE) % NVN_ENTRY_STRIDE)
    return 0;
  NvnProc *p = &g_proc[(a - NVN_ENTRY_BASE) / NVN_ENTRY_STRIDE];
  p->calls++;
  nvn_trace_push((unsigned)(p - g_proc), c->x);
  if (name_has(p->name, "DrawArrays") || name_has(p->name, "DrawElements") ||
      name_has(p->name, "DrawTransformFeedback"))
    g_draw_calls++;
  if (name_has(p->name, "ClearColor") || name_has(p->name, "ClearDepth"))
    g_clear_calls++;
  if (name_has(p->name, "Present")) g_presents++;
  if (name_has(p->name, "CommandBufferCallCommands") || name_has(p->name, "CommandBufferDraw"))
    g_cmd_calls++;
  if (nvn_specific(c, p)) return 1;
  switch (p->kind) {
    case K_VOID: c->x[0] = 0; break;
    case K_TRUE: c->x[0] = 1; break;
    case K_GET_VALUE: c->x[0] = 0; break;
    case K_PROC_ADDR: {
      char name[72];
      guest_str_at(c, c->x[1], name, sizeof name);
      unsigned before = g_proc_count;
      NvnProc *q = proc_find(name);
      /* Announce each newly resolved proc once: bring-up tests key off these. */
      if (q && g_proc_count != before) fprintf(stderr, "[nvn] proc %s\n", name);
      c->x[0] = q ? proc_addr(q) : 0;
      break;
    }
    case K_DEVICE_INT: {
      /* void nvnDeviceGetInteger(device, pname, int *out): x0 device,
         x1 pname, x2 out.  BOTW checks pname 0 == 0x35 and pname 1 >= 0x137
         immediately after device init (graphics feature level); report a
         device that satisfies those and zero for anything else. */
      uint64_t pname = c->x[1], out = c->x[2];
      uint32_t v = 0;
      /* Log the feature-level answers once: the bring-up tests and the page
         milestone markers key off these lines. */
      if (pname == 0) {
        v = 0x35;
        { static int once; if (!once++) fprintf(stderr, "[nvn] DeviceGetInteger pname=0 -> 0x35\n"); }
      } else if (pname == 1) {
        v = 0x137;
        { static int once; if (!once++) fprintf(stderr, "[nvn] DeviceGetInteger pname=1 -> 0x137\n"); }
      }
      if (out) nx_st32(c, out, v);
      c->x[0] = 0;
      break;
    }
    case K_WINDOW_ACQ:
    case K_QUEUE_ACQ: {
      NvnWinState *w = win_state(c, c->x[p->kind == K_WINDOW_ACQ ? 0 : 1]);
      if (!w || !w->builder.count) { c->x[0] = 1; break; } /* NATIVE_ERROR */
      unsigned slot = w->next++ % w->builder.count;
      if (p->kind == K_WINDOW_ACQ && c->x[1]) {
        NvnObj *sync = nvn_obj(c->x[1], O_SYNC, 1);
        if (sync) { sync->a = ++g_sync_value; sync->i0 = 1; }
      }
      if (c->x[2]) nx_st32(c, c->x[2], slot);
      c->x[0] = 0; /* NVN_{WINDOW,QUEUE}_ACQUIRE_TEXTURE_RESULT_SUCCESS */
      break;
    }
    case K_SYNC_WAIT: c->x[0] = 1; break;
    case K_FENCE_SYNC: c->x[0] = 1; break;
    default:
      if (!p->logged) {
        p->logged = 1;
        fprintf(stderr, "[nvn] unimplemented %s(x0=%#llx x1=%#llx x2=%#llx x3=%#llx)\n", p->name,
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned long long)c->x[3]);
      }
      c->x[0] = 0;
      break;
  }
  return 1;
}

/* Renderer interface (exported to the worker): frame counters and the guest's
   latest clear colour, so the host can present the frame the guest is drawing.
   Everything here takes/returns integers directly — no pointer arguments, since
   the JS side has no _malloc. */
static uint32_t pack_unorm8(float v) {
  if (!(v > 0.0f)) return 0;
  if (v >= 1.0f) return 255;
  return (uint32_t)(v * 255.0f + 0.5f);
}
__attribute__((used)) uint32_t nx_nvn_presents(void) { return (uint32_t)g_presents; }
__attribute__((used)) uint32_t nx_nvn_draws(void) { return (uint32_t)g_draw_calls; }
__attribute__((used)) uint32_t nx_nvn_clears(void) { return (uint32_t)g_clear_calls; }
__attribute__((used)) uint32_t nx_nvn_last_clear_rgba(void) {
  if (!g_have_clear) return 0;
  return (pack_unorm8(g_last_clear[3]) << 24) | (pack_unorm8(g_last_clear[2]) << 16) |
         (pack_unorm8(g_last_clear[1]) << 8) | pack_unorm8(g_last_clear[0]);
}
/* Optional float form for callers that can supply a scratch address. */
__attribute__((used)) int nx_nvn_last_clear(float *out) {
  if (out) memcpy(out, g_last_clear, sizeof g_last_clear);
  return g_have_clear;
}
__attribute__((used)) uint32_t nx_nvn_last_clear_mask(void) { return (uint32_t)g_last_clear_mask; }
/* Guest window size: the canvas size the host presents until the native-window
   callbacks are captured (the guest builds the window against 1280x720). */
__attribute__((used)) uint32_t nx_nvn_window_w(void) { return 1280; }
__attribute__((used)) uint32_t nx_nvn_window_h(void) { return 720; }
__attribute__((used)) uint32_t nx_nvn_present_storage_lo(void) { return (uint32_t)g_present_storage; }
__attribute__((used)) uint32_t nx_nvn_present_storage_hi(void) { return (uint32_t)(g_present_storage >> 32); }
__attribute__((used)) uint32_t nx_nvn_present_snapshot(void) { return g_present_snapshot; }
__attribute__((used)) uint64_t nx_nvn_present_crop(void) {
  return __atomic_load_n(&g_present_crop, __ATOMIC_ACQUIRE);
}
__attribute__((used)) uint32_t nx_nvn_present_w(void) { return g_present_w; }
__attribute__((used)) uint32_t nx_nvn_present_h(void) { return g_present_h; }

/* Shader-set ring (see NvnShaderKey): total sets recorded, the ring address
   and its capacity, plus the guest arena so the worker can read both. */
__attribute__((used)) uint32_t nx_nvn_shader_sets(void) { return g_shader_key_count; }
__attribute__((used)) uint32_t nx_nvn_shader_set_addr(void) { return (uint32_t)(uintptr_t)g_shader_keys; }
__attribute__((used)) uint32_t nx_nvn_shader_set_cap(void) { return NVN_SHADER_KEYS; }
__attribute__((used)) uint32_t nx_nvn_mem_addr(void) { return (uint32_t)(uintptr_t)nx_mem; }
__attribute__((used)) uint32_t nx_nvn_mem_size(void) { return (uint32_t)nx_mem_size; }
/* Guest address -> arena offset, with the same PAC fold and alias-window
   redirection the interpreter uses. The worker adds nx_nvn_mem_addr() to this
   to read any address a draw packet names. 0xFFFFFFFF = unmapped.
   Arguments are split lo/hi so JS callers avoid BigInt on the hot path. */
__attribute__((used)) uint32_t nx_nvn_g2p(uint32_t lo, uint32_t hi) {
  uint64_t a = (uint64_t)lo | ((uint64_t)hi << 32);
  if (a > 0xFFFFFFFFull && (uint32_t)a < nx_mem_size) a = (uint32_t)a;
  if (a >= NX_ALIAS_BASE && a < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
    uint32_t phys = nx_alias_map[(a - NX_ALIAS_BASE) >> 12];
    if (phys == NX_PAGE_UNMAPPED) return 0xFFFFFFFFu;
    a = (uint64_t)phys + (a & 0xFFF);
  }
  return a < nx_mem_size ? (uint32_t)a : 0xFFFFFFFFu;
}

/* Copy while holding the reference lock; JS then owns its copy even after
   the native draw ring wraps or the command buffer is finalized. */
__attribute__((used)) uint32_t nx_nvn_uniform_scratch(void) { return (uint32_t)(uintptr_t)g_uniform_scratch; }
__attribute__((used)) uint32_t nx_nvn_uniform_version(void) { return g_uniform_scratch_version; }
__attribute__((used)) uint32_t nx_nvn_inline_failures(void) { return g_inline_failures; }
__attribute__((used)) uint32_t nx_nvn_draw_uniform_read(uint32_t sequence, uint32_t stage, uint32_t idx) {
  if (!sequence || stage >= NVN_STAGES || idx >= NVN_UB_PER_STAGE) return 0;
  obj_lock();
  unsigned slot = (sequence - 1) % NVN_DRAW_SLOTS;
  NvnDrawUniform *u = &g_draw_uniforms[slot][stage][idx];
  uint32_t size = 0;
  if (__atomic_load_n(&g_draws[slot].seq, __ATOMIC_ACQUIRE) == sequence && u->image) {
    size = u->size; g_uniform_scratch_version = u->image->serial;
    for (uint32_t i = 0; i < size;) {
      uint32_t off = u->offset + i, page = off / NVN_INLINE_PAGE, in = off % NVN_INLINE_PAGE;
      uint32_t n = NVN_INLINE_PAGE - in; if (n > size - i) n = size - i;
      memcpy(g_uniform_scratch + i, u->image->pages[page]->data + in, n); i += n;
    }
  }
  obj_unlock(); return size;
}

/* C1 trace surface: the raw call ring and the procedure table (name at +0,
   kind byte at +72). The worker reads both through the wasm heap. */
__attribute__((used)) uint32_t nx_nvn_trace_count(void) { return g_trace_count; }
__attribute__((used)) uint32_t nx_nvn_trace_addr(void) { return (uint32_t)(uintptr_t)g_trace; }
__attribute__((used)) uint32_t nx_nvn_trace_cap(void) { return NVN_TRACE_SLOTS; }
__attribute__((used)) uint32_t nx_nvn_trace_size(void) { return (uint32_t)sizeof(NvnTrace); }
__attribute__((used)) uint32_t nx_nvn_proc_count(void) { return g_proc_count; }
__attribute__((used)) uint32_t nx_nvn_proc_addr(void) { return (uint32_t)(uintptr_t)g_proc; }
__attribute__((used)) uint32_t nx_nvn_proc_size(void) { return (uint32_t)sizeof(NvnProc); }

/* C1 draw ring (see NvnDrawPacket): the worker reads slots in order and replays
   each packet once. Counts are monotonic; slot = (seq - 1) % slots. */
__attribute__((used)) uint32_t nx_nvn_draw_count(void) {
  return __atomic_load_n(&g_draw_seq, __ATOMIC_ACQUIRE);
}
__attribute__((used)) uint32_t nx_nvn_draw_addr(void) { return (uint32_t)(uintptr_t)g_draws; }
__attribute__((used)) uint32_t nx_nvn_draw_size(void) { return (uint32_t)sizeof(NvnDrawPacket); }
__attribute__((used)) uint32_t nx_nvn_draw_slots(void) { return NVN_DRAW_SLOTS; }
__attribute__((used)) uint32_t nx_nvn_draw_color_state_off(void) { return (uint32_t)offsetof(NvnDrawPacket, color_state); }
__attribute__((used)) uint32_t nx_nvn_draw_blend_state_off(void) { return (uint32_t)offsetof(NvnDrawPacket, blend_state); }
__attribute__((used)) uint32_t nx_nvn_draw_blend_states_off(void) { return (uint32_t)offsetof(NvnDrawPacket, blend_states); }

/* Stage-loader state the host uses to pace the replay: while the guest is
   still loading, replaying every draw competes with its loader threads. */
__attribute__((used)) uint32_t nx_nvn_stage_state(void) {
  uint32_t st = 0xffffffffu;
  if (0x3c9f420ull + 4 <= nx_mem_size) memcpy(&st, nx_mem + 0x3c9f420ull, 4);
  return st;
}

/* Stage loader's load status ([scene+0x8d0]+0x40): 6 means the current load
   is complete and the fade may proceed. */
__attribute__((used)) uint32_t nx_nvn_load_state(void) {
  uint32_t v = 0xffffffffu;
  if (0x3c9f320ull + 8 <= nx_mem_size) {
    uint64_t sc = 0;
    memcpy(&sc, nx_mem + 0x3c9f320ull, 8);
    if (sc && sc + 0x8d8 <= nx_mem_size) {
      uint64_t o = 0;
      memcpy(&o, nx_mem + sc + 0x8d0, 8);
      if (o && o + 0x44 <= nx_mem_size) memcpy(&v, nx_mem + o + 0x40, 4);
    }
  }
  return v;
}

/* Texture descriptor for a bound handle: fills g_tex_desc (24 u32, layout
   documented in runtime/web/nvn-replay.js) and returns 1, or returns 0 when
   the handle does not resolve to a texture with storage. */
__attribute__((used)) uint32_t nx_nvn_tex_scratch(void) { return (uint32_t)(uintptr_t)g_tex_desc; }
/* Non-faulting guest->arena resolver for the export path (no Ctx here). */
static int tex_guest_addr(uint64_t guest, size_t n, uint64_t *out) {
  uint64_t a = guest;
  if (a > 0xFFFFFFFFull && (uint32_t)a < nx_mem_size) a = (uint32_t)a;
  if (a >= NX_ALIAS_BASE && a < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
    uint32_t phys = nx_alias_map[(a - NX_ALIAS_BASE) >> 12];
    if (phys == NX_PAGE_UNMAPPED) return 0;
    a = (uint64_t)phys + (a & 0xFFF);
  }
  if (a > nx_mem_size || n > nx_mem_size - a) return 0;
  *out = a;
  return 1;
}
static int tex_desc_words(uint32_t id, uint32_t *w) {
  memset(w, 0, 24 * sizeof *w);
  if (id >= NVN_TEX_MAX) { w[22] = 2; return 0; }
  NvnTexReg *r = &g_tex_reg[id];
  w[2] = r->has_state;                                  /* snapshot present? */
  w[3] = (uint32_t)r->pool;
  w[23] = (uint32_t)r->tex;
  if (!r->tex) { w[22] = 3; return 0; }                 /* never registered */
  uint32_t fmt = r->fmt, tgt = r->tgt, wd = r->w, ht = r->h, dp = r->d;
  uint32_t lv = r->levels, sm = r->samples, fl = r->flags;
  uint32_t st = r->stride, pk = r->pkg, sw = r->swz;
  uint64_t poolg = r->pool, off = r->off, storage = 0;
  if (!r->has_state) {
    /* Registration happened before the object was valid; fall back to the
       live object once, in case registration precedes initialization. */
    uint64_t gpa;
    NvnTexState *s = NULL;
    if (tex_guest_addr(r->tex, sizeof(NvnTexState), &gpa)) {
      NvnTexState *t = (NvnTexState *)(nx_mem + gpa);
      if (t->magic == NX_TXT_MAGIC) s = t;
    }
    if (s) {
      fmt = s->format; tgt = ts_target(s); wd = s->width; ht = s->height; dp = s->depth;
      lv = ts_levels(s); sm = ts_samples(s); fl = s->flags; st = s->stride; pk = ts_pkg(s); sw = ts_swz(s);
      poolg = s->pool; off = s->off;
    } else {
      NvnObj *t = nvn_obj(r->tex, O_TEXTURE, 0);
      if (!t) { w[22] = 4; return 0; }                  /* no texture object */
      fmt = (uint32_t)t->d; tgt = (uint32_t)t->i4;
      wd = (uint32_t)t->i0; ht = (uint32_t)t->i1; dp = (uint32_t)t->i2;
      lv = (uint32_t)t->i3; sm = (uint32_t)t->i5; fl = (uint32_t)t->i6;
      st = (uint32_t)(t->e >> 32); pk = (uint32_t)t->i7; sw = (uint32_t)(t->e & 0xffffu);
      poolg = t->a; off = t->b;
    }
  }
  /* Some engine-built textures (the window swapchain pair, fmt RGB10A2 in a
     dedicated pool) reach Initialize with format and storage but no size:
     the engine sets the size through a builder object it does not pass in.
     The guest window is 1280x720, which is the swapchain size, so use it. */
  if (fmt && (!wd || !ht) && tgt <= 1) { wd = 1280; ht = 720; }
  if (!dp) dp = 1;
  if (!lv) lv = 1;
  NvnObj *pool = poolg ? nvn_obj(poolg, O_MEMPOOL, 0) : NULL;
  if (pool && pool->a) storage = pool->a + off;
  w[0] = (uint32_t)storage; w[1] = (uint32_t)(storage >> 32);
  w[4] = fmt; w[5] = tgt; w[6] = wd; w[7] = ht; w[8] = dp;
  w[9] = lv; w[10] = sm; w[11] = st; w[12] = fl; w[13] = pk; w[14] = sw;
  w[15] = r->v_base_level; w[16] = r->v_levels;
  w[17] = r->v_min_layer;  w[18] = r->v_layers;
  w[19] = r->v_format; w[20] = r->v_target; w[21] = r->v_swizzle;
  if (!fmt || !wd || !ht) { w[22] = 5; return 0; }
  if (!storage) { w[22] = 6; return 0; }                /* pool without storage */
  w[22] = 1;
  return 1;
}

/* Per-bind descriptor snapshots: the guest reuses both NVNtexture memory and
   pool ids, so the only correct descriptor for a draw is the one the id had
   when that draw bound it. Descriptors are interned so a packet carries a
   small serial instead of 24 words per slot. */
#define NVN_TEX_SNAP_MAX (1u << 18)
#define NVN_TEX_SNAP_HASH (1u << 19)
static uint32_t g_tex_snap[NVN_TEX_SNAP_MAX][24];
static uint32_t g_tex_snap_hash[NVN_TEX_SNAP_HASH];   /* snapshot index + 1 */
static uint32_t g_tex_snap_count;

static uint32_t snap_intern_words(const uint32_t *w) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 24; i++) { h ^= w[i]; h *= 16777619u; }
  h &= NVN_TEX_SNAP_HASH - 1;
  obj_lock();
  for (uint32_t probe = 0; probe < NVN_TEX_SNAP_HASH; probe++) {
    uint32_t slot = (h + probe) & (NVN_TEX_SNAP_HASH - 1);
    uint32_t v = g_tex_snap_hash[slot];
    if (!v) {
      if (g_tex_snap_count == NVN_TEX_SNAP_MAX) { obj_unlock(); return 0; }
      uint32_t idx = g_tex_snap_count++;
      memcpy(g_tex_snap[idx], w, 24 * sizeof(uint32_t));
      g_tex_snap_hash[slot] = idx + 1;
      obj_unlock();
      return idx + 1;
    }
    if (!memcmp(g_tex_snap[v - 1], w, 24 * sizeof(uint32_t))) { obj_unlock(); return v; }
  }
  obj_unlock();
  return 0;
}

static uint32_t tex_snap_intern(uint32_t id) {
  uint32_t w[24];
  if (!tex_desc_words(id, w) || w[22] != 1) return 0;
  return snap_intern_words(w);
}

/* Same descriptor, resolved from an NVNtexture object pointer (render targets
   and window textures are named by pointer, not by pool id). */
static int tex_desc_ptr_words(uint64_t tp, uint32_t *w) {
  memset(w, 0, 24 * sizeof *w);
  nx_nvn_view_words(NULL, w);
  uint32_t fmt = 0, tgt = 0, wd = 0, ht = 0, dp = 0, lv = 0, sm = 0, fl = 0, st = 0, pk = 0, sw = 0;
  uint64_t poolg = 0, off = 0, storage = 0, gpa;
  NvnTexState *s = NULL;
  if (tp && tex_guest_addr(tp, sizeof(NvnTexState), &gpa)) {
    NvnTexState *t = (NvnTexState *)(nx_mem + gpa);
    if (t->magic == NX_TXT_MAGIC) s = t;
  }
  if (s) {
    fmt = s->format; tgt = ts_target(s); wd = s->width; ht = s->height; dp = s->depth;
    lv = ts_levels(s); sm = ts_samples(s); fl = s->flags; st = s->stride;
    pk = ts_pkg(s); sw = ts_swz(s); poolg = s->pool; off = s->off;
  } else {
    NvnObj *t = tp ? nvn_obj(tp, O_TEXTURE, 0) : NULL;
    if (!t) { w[22] = 4; w[23] = (uint32_t)tp; return 0; }
    fmt = (uint32_t)t->d; tgt = (uint32_t)t->i4;
    wd = (uint32_t)t->i0; ht = (uint32_t)t->i1; dp = (uint32_t)t->i2;
    lv = (uint32_t)t->i3; sm = (uint32_t)t->i5; fl = (uint32_t)t->i6;
    st = (uint32_t)(t->e >> 32); pk = (uint32_t)t->i7; sw = (uint32_t)(t->e & 0xffffu);
    poolg = t->a; off = t->b;
  }
  if (fmt && (!wd || !ht) && tgt <= 1) { wd = 1280; ht = 720; }
  if (!dp) dp = 1;
  if (!lv) lv = 1;
  NvnObj *pool = poolg ? nvn_obj(poolg, O_MEMPOOL, 0) : NULL;
  if (pool && pool->a) storage = pool->a + off;
  w[0] = (uint32_t)storage; w[1] = (uint32_t)(storage >> 32);
  w[4] = fmt; w[5] = tgt; w[6] = wd; w[7] = ht; w[8] = dp;
  w[9] = lv; w[10] = sm; w[11] = st; w[12] = fl; w[13] = pk; w[14] = sw;
  w[23] = (uint32_t)tp;
  if (!fmt || !wd || !ht) { w[22] = 5; return 0; }
  if (!storage) { w[22] = 6; return 0; }
  w[22] = 1;
  return 1;
}

static uint32_t tex_snap_intern_ptr(uint64_t tp) {
  uint32_t w[24];
  if (!tex_desc_ptr_words(tp, w) || w[22] != 1) return 0;
  return snap_intern_words(w);
}

static uint32_t tex_snap_intern_view(Ctx *c, uint64_t tp, uint64_t view) {
  uint32_t w[24];
  if (!tex_desc_ptr_words(tp, w) || w[22] != 1) return 0;
  nx_nvn_view_words(view ? nx_mem + nx_g2p(view, 16, c->pc) : NULL, w);
  return snap_intern_words(w);
}

static int tex_snap_read_locked(uint32_t serial, uint32_t *words) {
  int valid = serial && serial <= g_tex_snap_count;
  if (valid) memcpy(words, g_tex_snap[serial - 1], 24 * sizeof *words);
  return valid;
}
static int tex_snap_read(uint32_t serial, uint32_t *words) {
  obj_lock(); int valid = tex_snap_read_locked(serial, words);
  obj_unlock(); return valid;
}

__attribute__((used)) uint32_t nx_nvn_tex_snap_count(void) { return g_tex_snap_count; }
__attribute__((used)) int nx_nvn_tex_snap(uint32_t serial) {
  if (!serial || serial > g_tex_snap_count) return 0;
  memcpy(g_tex_desc, g_tex_snap[serial - 1], 24 * sizeof(uint32_t));
  return 1;
}

/* Descriptor for an NVNtexture object pointer (render targets, write targets). */
__attribute__((used)) int nx_nvn_tex_ptr_desc(uint32_t lo, uint32_t hi) {
  uint64_t tp = (uint64_t)lo | ((uint64_t)hi << 32);
  return tex_desc_ptr_words(tp, g_tex_desc);
}

__attribute__((used)) int nx_nvn_tex_desc(uint32_t lo, uint32_t hi) {
  if (hi) { memset(g_tex_desc, 0, 24 * sizeof(uint32_t)); g_tex_desc[22] = 2; return 0; }
  return tex_desc_words(lo & 0xFFFFFu, g_tex_desc);
}
__attribute__((used)) uint32_t nx_nvn_smp_scratch(void) { return (uint32_t)(uintptr_t)g_smp_desc; }
__attribute__((used)) uint32_t nx_nvn_smp_regs(void) { return g_smp_regs; }
/* Sampler parameters for one pool id (defaults when it was never registered);
   returns 1 when the id was registered. */
__attribute__((used)) int nx_nvn_smp_desc(uint32_t id) {
  NvnSmpPar p;
  int ok = 0;
  obj_lock();
  if (id < NVN_SMP_MAX && (g_smp_valid[id >> 5] & (1u << (id & 31)))) {
    p = g_smp_reg[id];
    ok = 1;
  } else {
    smp_defaults(&p);
  }
  obj_unlock();
  uint32_t *w = g_smp_desc;
  w[0] = p.minf; w[1] = p.magf;
  w[2] = p.ws; w[3] = p.wt; w[4] = p.wr;
  w[5] = p.cmp_mode; w[6] = p.cmp_func; w[7] = p.reduction;
  memcpy(&w[8], &p.lod_min, 4); memcpy(&w[9], &p.lod_max, 4);
  memcpy(&w[10], &p.lod_bias, 4); memcpy(&w[11], &p.aniso, 4);
  return ok;
}
__attribute__((used)) uint32_t nx_nvn_tex_regs(void) { return g_tex_regs; }
__attribute__((used)) uint32_t nx_nvn_tex_binds(void) { return g_tex_binds; }
__attribute__((used)) uint32_t nx_nvn_tex_binds_nz(void) { return g_tex_bind_nz; }
__attribute__((used)) uint32_t nx_nvn_tex_init_ok(void) { return g_tex_init_ok; }
__attribute__((used)) uint32_t nx_nvn_tex_init_missing(void) { return g_tex_init_missing; }
__attribute__((used)) uint32_t nx_nvn_tex_init_nodims(void) { return g_tex_init_nodims; }
__attribute__((used)) uint32_t nx_nvn_tex_log_addr(void) { return (uint32_t)(uintptr_t)g_tex_log; }
__attribute__((used)) uint32_t nx_nvn_tex_log_count(void) { return __atomic_load_n(&g_tex_log_seq, __ATOMIC_ACQUIRE); }
__attribute__((used)) uint32_t nx_nvn_tex_log_size(void) { return (uint32_t)sizeof(NvnTexLog); }
__attribute__((used)) uint32_t nx_nvn_tex_log_cap(void) { return NVN_TEX_LOG; }
__attribute__((used)) uint32_t nx_nvn_tex_small_addr(void) { return (uint32_t)(uintptr_t)g_tex_small; }
__attribute__((used)) uint32_t nx_nvn_tex_small_count(void) { return __atomic_load_n(&g_tex_small_seq, __ATOMIC_ACQUIRE); }
__attribute__((used)) uint32_t nx_nvn_tex_small_size(void) { return (uint32_t)sizeof(NvnTexLog); }
__attribute__((used)) uint32_t nx_nvn_tex_small_cap(void) { return NVN_TEX_LOG; }
__attribute__((used)) uint32_t nx_nvn_tex_write_addr(void) { return (uint32_t)(uintptr_t)g_tex_writes; }
__attribute__((used)) uint32_t nx_nvn_tex_write_count(void) { return __atomic_load_n(&g_tex_write_seq, __ATOMIC_ACQUIRE); }
__attribute__((used)) uint32_t nx_nvn_tex_write_size(void) { return (uint32_t)sizeof(NvnWriteTexels); }
__attribute__((used)) uint32_t nx_nvn_tex_write_version(void) { return 2; }
__attribute__((used)) uint32_t nx_nvn_tex_write_cap(void) { return NVN_WRITE_LOG; }
__attribute__((used)) uint32_t nx_nvn_tex_copy_addr(void) { return (uint32_t)(uintptr_t)g_tex_copies; }
__attribute__((used)) uint32_t nx_nvn_tex_copy_count(void) { return __atomic_load_n(&g_tex_copy_seq, __ATOMIC_ACQUIRE); }
__attribute__((used)) uint32_t nx_nvn_tex_copy_size(void) { return (uint32_t)sizeof(NvnCopyTex); }
__attribute__((used)) uint32_t nx_nvn_tex_copy_cap(void) { return NVN_WRITE_LOG; }
__attribute__((used)) uint32_t nx_nvn_init_log_addr(void) { return (uint32_t)(uintptr_t)g_init_log; }
__attribute__((used)) uint32_t nx_nvn_init_log_count(void) { return __atomic_load_n(&g_init_log_seq, __ATOMIC_ACQUIRE); }
__attribute__((used)) uint32_t nx_nvn_init_log_size(void) { return (uint32_t)sizeof(NvnInitLog); }
__attribute__((used)) uint32_t nx_nvn_init_log_cap(void) { return NVN_INIT_LOG; }

/* nvnBootstrapLoader(const char* name): the entry for that proc. */void nx_nvn_bootstrap(Ctx *c) {
  char name[72];
  guest_str_at(c, c->x[0], name, sizeof name);
  unsigned before = g_proc_count;
  NvnProc *p = proc_find(name);
  /* Announce each newly resolved proc once (the device bootstrap resolves the
     core procs before the guest's own GetProcAddress loop runs). */
  if (p && g_proc_count != before) fprintf(stderr, "[nvn] proc %s\n", name);
  c->x[0] = p ? proc_addr(p) : 0;
  if (!p) fprintf(stderr, "[nvn] bootstrap: no proc for \"%s\"\n", name);
  (void)g_sampling;
}
