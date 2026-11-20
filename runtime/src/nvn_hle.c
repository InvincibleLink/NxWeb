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

#define NVN_ENTRY_BASE   0x0F000000ull
#define NVN_ENTRY_STRIDE 0x10ull
#define NVN_MAX_PROCS    2048
#define NVN_MAX_OBJS     2048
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
  int32_t i0, i1, i2, i3;
} NvnObj;

static NvnProc g_proc[NVN_MAX_PROCS];
static unsigned g_proc_count;
static NvnObj g_obj[NVN_MAX_OBJS];
static unsigned g_obj_count;
static uint64_t g_cmd_serial;
static int64_t g_sampling;

static int name_is(const char *n, const char *s) { return strcmp(n, s) == 0; }
static int name_has(const char *n, const char *s) { return strstr(n, s) != NULL; }

static NvnObj *nvn_obj(uint64_t key, int kind, int create) {
  for (unsigned i = 0; i < g_obj_count; i++)
    if (g_obj[i].key == key && g_obj[i].kind == kind) return &g_obj[i];
  if (!create || g_obj_count == NVN_MAX_OBJS) return NULL;
  NvnObj *o = &g_obj[g_obj_count++];
  memset(o, 0, sizeof *o);
  o->key = key;
  o->kind = kind;
  return o;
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

/* Object-visible semantics. Returns 1 when handled. */
static int nvn_specific(Ctx *c, NvnProc *p) {
  const char *n = p->name;
  uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2], a3 = c->x[3];

  if (name_is(n, "nvnCommandBufferEndRecording")) {
    c->x[0] = NVN_CMD_HANDLE_BASE + ++g_cmd_serial;
    return 1;
  }
  if (name_is(n, "nvnMemoryPoolBuilderSetStorage")) {
    NvnObj *o = nvn_obj(a0, O_MPB, 1);
    if (o) { o->a = a1; o->b = a2; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnMemoryPoolInitialize")) {
    NvnObj *b = nvn_obj(a1, O_MPB, 0), *o = nvn_obj(a0, O_MEMPOOL, 1);
    if (o && b) { o->a = b->a; o->b = b->b; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnMemoryPoolGetCpuAddress") || name_is(n, "nvnMemoryPoolGetGpuAddress")) {
    NvnObj *o = nvn_obj(a0, O_MEMPOOL, 0); c->x[0] = o ? o->a : 0; return 1;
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
  if (name_is(n, "nvnTextureBuilderSetStorage") || name_is(n, "nvnTextureBuilderSetMemoryPool")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    if (o) { o->a = a1; o->b = a2; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize1D")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = 1; o->i2 = 1; } c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize2D")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = (int32_t)a2; o->i2 = 1; } c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetSize3D")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1); if (o) { o->i0 = (int32_t)a1; o->i1 = (int32_t)a2; o->i2 = (int32_t)a3; } c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderSetWidth") || name_is(n, "nvnTextureBuilderSetHeight") ||
      name_is(n, "nvnTextureBuilderSetDepth") || name_is(n, "nvnTextureBuilderSetLevels") ||
      name_is(n, "nvnTextureBuilderSetSamples") || name_is(n, "nvnTextureBuilderSetFormat") ||
      name_is(n, "nvnTextureBuilderSetTarget")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 1);
    if (o) {
      if (name_is(n, "nvnTextureBuilderSetWidth")) o->i0 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetHeight")) o->i1 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetDepth")) o->i2 = (int32_t)a1;
      else if (name_is(n, "nvnTextureBuilderSetLevels")) o->i3 = (int32_t)a1;
      else o->d = (uint64_t)(uint32_t)a1;
    }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnTextureBuilderGetStorageSize")) {
    NvnObj *o = nvn_obj(a0, O_TEXB, 0);
    uint64_t px = o ? (uint64_t)(o->i0 > 0 ? o->i0 : 1) * (uint64_t)(o->i1 > 0 ? o->i1 : 1) *
                           (uint64_t)(o->i2 > 0 ? o->i2 : 1) : 1;
    c->x[0] = px * 4; return 1;
  }
  if (name_is(n, "nvnTextureBuilderGetStorageAlignment")) { c->x[0] = 0x1000; return 1; }
  if (name_is(n, "nvnTextureInitialize")) {
    NvnObj *b = nvn_obj(a1, O_TEXB, 0), *o = nvn_obj(a0, O_TEXTURE, 1);
    if (o) { if (b) *o = *b, o->kind = O_TEXTURE, o->key = a0; else memset(o, 0, sizeof *o), o->key = a0, o->kind = O_TEXTURE; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnTextureGetWidth")) { NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = o ? (uint64_t)(uint32_t)o->i0 : 0; return 1; }
  if (name_is(n, "nvnTextureGetHeight")) { NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = o ? (uint64_t)(uint32_t)o->i1 : 0; return 1; }
  if (name_is(n, "nvnTextureGetDepth")) { NvnObj *o = nvn_obj(a0, O_TEXTURE, 0); c->x[0] = o ? (uint64_t)(uint32_t)o->i2 : 0; return 1; }
  if (name_is(n, "nvnTextureGetStorageSize")) {
    NvnObj *o = nvn_obj(a0, O_TEXTURE, 0);
    uint64_t px = o ? (uint64_t)(o->i0 > 0 ? o->i0 : 1) * (uint64_t)(o->i1 > 0 ? o->i1 : 1) *
                           (uint64_t)(o->i2 > 0 ? o->i2 : 1) : 1;
    c->x[0] = px * 4; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetNativeWindow")) {
    NvnObj *o = nvn_obj(a0, O_WINB, 1); if (o) o->a = a1; c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetTextures")) {
    NvnObj *o = nvn_obj(a0, O_WINB, 1); if (o) { o->b = a1; o->c = a2; } c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowBuilderSetPresentInterval")) {
    NvnObj *o = nvn_obj(a0, O_WINB, 1); if (o) o->i0 = (int32_t)a1; c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnWindowInitialize")) {
    NvnObj *b = nvn_obj(a1, O_WINB, 0), *o = nvn_obj(a0, O_WINDOW, 1);
    if (o) { if (b) *o = *b; o->kind = O_WINDOW; o->key = a0; }
    c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnWindowGetNativeWindow")) {
    NvnObj *o = nvn_obj(a0, O_WINDOW, 0); c->x[0] = o ? o->a : 0; return 1;
  }
  if (name_is(n, "nvnWindowSetPresentInterval")) {
    NvnObj *o = nvn_obj(a0, O_WINDOW, 0); if (o) o->i0 = (int32_t)a1; c->x[0] = 0; return 1;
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
    nvn_obj(a0, O_CMDBUF, 1); c->x[0] = 1; return 1;
  }
  if (name_is(n, "nvnCommandBufferAddCommandMemory") || name_is(n, "nvnCommandBufferAddControlMemory")) {
    NvnObj *o = nvn_obj(a0, O_CMDBUF, 1);
    if (o) { o->a = a1; o->b = a2; o->c = a3; }
    c->x[0] = 0; return 1;
  }
  if (name_is(n, "nvnSyncInitialize")) { nvn_obj(a0, O_SYNC, 1); c->x[0] = 1; return 1; }
  if (name_is(n, "nvnSyncSetEventValue")) { NvnObj *o = nvn_obj(a0, O_SYNC, 1); if (o) o->a = a1; c->x[0] = 0; return 1; }
  if (name_is(n, "nvnSyncWait")) { c->x[0] = 0; return 1; }
  if (name_is(n, "nvnEventInitialize")) { nvn_obj(a0, O_EVENT, 1); c->x[0] = 1; return 1; }
  if (name_is(n, "nvnEventSetValue")) { NvnObj *o = nvn_obj(a0, O_EVENT, 1); if (o) o->a = a1; c->x[0] = 0; return 1; }
  if (name_is(n, "nvnEventGetValue")) { NvnObj *o = nvn_obj(a0, O_EVENT, 0); c->x[0] = o ? (uint32_t)o->a : 0; return 1; }
  return 0;
}

int nx_nvn_call(Ctx *c, uint64_t a) {
  if (a < NVN_ENTRY_BASE || a >= NVN_ENTRY_BASE + (uint64_t)g_proc_count * NVN_ENTRY_STRIDE ||
      (a - NVN_ENTRY_BASE) % NVN_ENTRY_STRIDE)
    return 0;
  NvnProc *p = &g_proc[(a - NVN_ENTRY_BASE) / NVN_ENTRY_STRIDE];
  p->calls++;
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
      static unsigned fetched;
      if (q && g_proc_count > before && fetched++ < 600) fprintf(stderr, "[nvn] proc %s\n", name);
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
      if (pname == 0) v = 0x35;
      else if (pname == 1) v = 0x137;
      if (out) nx_st32(c, out, v);
      { static unsigned gl; if (gl++ < 16)
          fprintf(stderr, "[nvn] DeviceGetInteger pname=%llu out=%#llx -> %#x\n",
                  (unsigned long long)pname, (unsigned long long)out, v); }
      c->x[0] = 0;
      break;
    }
    case K_WINDOW_ACQ:
      if (c->x[1]) memset(nx_mem + nx_g2p(c->x[1], 8, c->pc), 0, 8);
      if (c->x[2]) nx_st32(c, c->x[2], 0);
      c->x[0] = 0;
      break;
    case K_QUEUE_ACQ:
      if (c->x[2]) nx_st32(c, c->x[2], 0);
      c->x[0] = 0;
      break;
    case K_SYNC_WAIT: c->x[0] = 0; break;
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

/* nvnBootstrapLoader(const char* name): the entry for that proc. */
void nx_nvn_bootstrap(Ctx *c) {
  char name[72];
  guest_str_at(c, c->x[0], name, sizeof name);
  NvnProc *p = proc_find(name);
  static unsigned logged;
  if (p && !p->logged && logged++ < 600) fprintf(stderr, "[nvn] proc %s\n", name);
  c->x[0] = p ? proc_addr(p) : 0;
  if (!p) fprintf(stderr, "[nvn] bootstrap: no proc for \"%s\"\n", name);
  (void)g_sampling;
}
