// Symbol-level HLE overrides: the reference runtime resolves these imports to host
// functions; the AOT build intercepts the same SDK entry points in the dispatcher.
#include "cpu.h"

/* Share the stack/TLS reservations with thread startup and guard checks. */
#include "guest_layout.h"

typedef void (*OvFn)(Ctx *);
typedef struct { uint64_t a; OvFn f; } Ov;
/* TEMP DEBUG: scan a guest range for the crashing element's shape: a
   zero-extended 32-bit value with low three bits == 1 inside the model heap.
   Budgeted so large loader copies cannot stall the run. */
static uint64_t nx_scan_budget = 512ull * 1024 * 1024;
void nx_scan_tagged(Ctx *c, uint64_t va, uint64_t n, const char *tag) {
  static unsigned hits;
  if (hits >= 40 || !va || !n) return;
  if (va >= nx_mem_size) return;
  if (n > nx_mem_size - va) n = nx_mem_size - va;
  if (n > nx_scan_budget) return;
  nx_scan_budget -= n;
  const uint8_t *base = nx_mem + va;
  for (uint64_t o = 0; o + 8 <= n; o += 4) {
    uint64_t value;
    memcpy(&value, base + o, 8);
    if (value == 0xca674101ull) {
      hits++;
      fprintf(stderr, "[bscan] tag=%s va=%#llx off=%#llx value=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
              tag ? tag : "?", (unsigned long long)va, (unsigned long long)o,
              (unsigned long long)value, (unsigned long long)(c ? c->pc : 0),
              (unsigned long long)(c ? c->x[30] : 0),
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
}

extern int nx_override(Ctx *c, uint64_t a);

/* TEMP DEBUG: last descriptor seen at the element publisher (0x24e8da0) and
   its publish count. A small per-descriptor table keeps the comparison valid
   even when several descriptors are published/consumed concurrently. */
uint64_t nx_pub_desc;
uint32_t nx_pub_cnt;
struct NxPub { uint64_t desc; uint32_t cnt; };
static struct NxPub nx_ptab[64];

/* TEMP DEBUG: track element arrays returned by the publisher so ordinary
   stores of any width into record+0 can be attributed to the writer. */
struct NxListWatch { uint64_t base; uint32_t count; };
static struct NxListWatch nx_lw[128];
static unsigned char nx_lw_lock;
void nx_watch_list_add(uint64_t base, uint32_t count) {
  if (!base || !count || count > 256) return;
  while (__atomic_test_and_set(&nx_lw_lock, __ATOMIC_ACQUIRE)) {}
  unsigned h=(unsigned)((base>>4)^(base>>20))&127u;
  for (unsigned i=0;i<128;i++) {
    unsigned k=(h+i)&127u;
    if (nx_lw[k].base==base || nx_lw[k].base==0) {
      __atomic_store_n(&nx_lw[k].count,count,__ATOMIC_RELAXED);
      __atomic_store_n(&nx_lw[k].base,base,__ATOMIC_RELEASE);
      __atomic_clear(&nx_lw_lock,__ATOMIC_RELEASE);
      return;
    }
  }
  __atomic_clear(&nx_lw_lock,__ATOMIC_RELEASE);
}
int nx_watch_list_hit(uint64_t a,unsigned sz,uint64_t *base_out,uint32_t *idx_out) {
  for(unsigned k=0;k<128;k++) {
    uint64_t b=__atomic_load_n(&nx_lw[k].base,__ATOMIC_ACQUIRE);
    uint32_t n=__atomic_load_n(&nx_lw[k].count,__ATOMIC_ACQUIRE);
    if(!b||!n||a<b||a+sz<b||a+sz>b+(uint64_t)n*0x18ull)continue;
    uint64_t off=a-b,record=off/0x18ull,within=off%0x18ull;
    if(record<n&&within<0x18ull&&within+sz>0) {
      if(base_out)*base_out=b;if(idx_out)*idx_out=(uint32_t)record;return 1;
    }
  }
  return 0;
}
void nx_pub_note(uint64_t d, uint32_t c) {
  if (!d) return;
  unsigned h = (unsigned)((d >> 4) ^ (d >> 20)) & 63u;
  for (unsigned i = 0; i < 64; i++) {
    unsigned k = (h + i) & 63u;
    if (nx_ptab[k].desc == d || nx_ptab[k].desc == 0) {
      nx_ptab[k].desc = d; nx_ptab[k].cnt = c; return;
    }
  }
}
int nx_pub_get(uint64_t d, uint32_t *c) {
  for (unsigned k = 0; k < 64; k++)
    if (nx_ptab[k].desc == d) { if (c) *c = nx_ptab[k].cnt; return 1; }
  return 0;
}

/* TEMP DEBUG: per-host-thread ring of the last dispatches into the
   title-scene consumer (0x24eec60..), dumped by nx_fault so the crashing
   call's entry registers survive any logging cap. */
static __thread struct { uint64_t a, x0, x1, x9; uint32_t st; } nx_ering[16];
static __thread unsigned nx_ering_n;
__attribute__((used)) void nx_dump_entry_ring(void) {
  unsigned n = nx_ering_n < 16 ? nx_ering_n : 16;
  for (unsigned i = 0; i < n; i++) {
    unsigned k = (nx_ering_n - n + i) & 15u;
    fprintf(stderr, "[ering] a=%#llx x0=%#llx x1=%#llx x9=%#llx st=%u\n",
            (unsigned long long)nx_ering[k].a, (unsigned long long)nx_ering[k].x0,
            (unsigned long long)nx_ering[k].x1, (unsigned long long)nx_ering[k].x9,
            (unsigned)nx_ering[k].st);
  }
}

/* TEMP DEBUG: last descriptors observed at the actual external-list block,
   recorded per host thread so nx_fault can inspect the crashing thread's list. */
struct NxDescRing { uint64_t desc, base; uint32_t count, st; };
static __thread struct NxDescRing nx_desc_ring[32];
static __thread unsigned nx_desc_ring_n;
__attribute__((used)) void nx_note_desc(uint64_t desc, uint32_t st) {
  if (!desc || desc + 0x90ull > nx_mem_size) return;
  uint64_t pb = nx_g2p(desc + 0x88ull, 8, 0);
  uint64_t pc = nx_g2p(desc + 0x80ull, 4, 0);
  unsigned k = nx_desc_ring_n++ & 31u;
  nx_desc_ring[k].desc = desc;
  nx_desc_ring[k].base = nx_phys64(pb);
  nx_desc_ring[k].count = nx_phys32(pc);
  nx_desc_ring[k].st = st;
}
__attribute__((used)) void nx_dump_descriptor_ring(void) {
  unsigned n = nx_desc_ring_n < 32 ? nx_desc_ring_n : 32;
  for (unsigned i = 0; i < n; i++) {
    unsigned k = (nx_desc_ring_n - n + i) & 31u;
    uint64_t b = nx_desc_ring[k].base; uint32_t c = nx_desc_ring[k].count;
    fprintf(stderr, "[dring] desc=%#llx base=%#llx count=%u st=%u\n",
            (unsigned long long)nx_desc_ring[k].desc, (unsigned long long)b,
            c, nx_desc_ring[k].st);
    if (!b || c > 64 || b + (uint64_t)c * 0x18ull > nx_mem_size) continue;
    for (uint32_t j = 0; j < c; j++) {
      uint64_t rec = b + (uint64_t)j * 0x18ull, val = 0;
      memcpy(&val, nx_mem + rec, 8);
      if (val == 0xca674101ull) {
        uint32_t f8; uint16_t fc, fe;
        memcpy(&f8, nx_mem + rec + 8, 4);
        memcpy(&fc, nx_mem + rec + 12, 2);
        memcpy(&fe, nx_mem + rec + 14, 2);
        fprintf(stderr, "[dring-bad] desc=%#llx base=%#llx count=%u idx=%u rec=%#llx val=%#llx fields=%#x/%#x/%#x\n",
                (unsigned long long)nx_desc_ring[k].desc, (unsigned long long)b,
                c, j, (unsigned long long)rec, (unsigned long long)val,
                f8, fc, fe);
      }
    }
  }
}

static void ret0(Ctx *c) { c->x[0] = 0; }
/* A host no-op guest entry used to seed an empty std::function invoker during
   bring-up (see the BOTW capture-handler shim in nx_boot). */
#define NX_HLE_NOP_ADDR 0x0F7FFFF0ull
static void nx_hle_nop(Ctx *c) { c->x[0] = 0; }
extern int nx_stack_guard_ok(uint64_t dst, uint64_t size, uint64_t reserve);
static void nx_aoc_list(Ctx *c) { c->x[0] = 0; } /* ListAddOnContent: no DLC content */
static void nx_check_guard(Ctx *c) {
  uint64_t th = c->x[0], dst = c->x[1], size = c->x[2], resv = c->x[3];
  uint64_t base = nx_ld64(c, th + 8) << 12;
  uint64_t endp = nx_ld64(c, th + 0x10) << 12;
  int ok;
  if (base >= GUEST_STACK_REGION && base < GUEST_STACK_REGION + GUEST_STACK_REGION_SIZE) {
    /* alias-stack allocator: keep guard-page bookkeeping against the stack maps */
    ok = nx_stack_guard_ok(dst, size, resv);
  } else {
    /* generic AddressSpaceAllocator (shared memory, code aliases, ...): the
       allocator's own fields describe the usable window [base+reserve,
       end-reserve]; AllocateSpace hands out from that window. */
    uint64_t lo = base + resv;
    uint64_t hi = endp >= resv ? endp - resv : 0;
    ok = size != 0 && dst >= lo && dst <= hi && dst + size <= hi;
  }
  static unsigned gl;
  if (!ok && gl++ < 12)
    fprintf(stderr, "[as] CheckGuardSpace FAIL dst=%#llx size=%#llx resv=%#llx this=%#llx base=%#llx end=%#llx lr=%#llx\n",
            (unsigned long long)dst, (unsigned long long)size, (unsigned long long)resv,
            (unsigned long long)th, (unsigned long long)base, (unsigned long long)endp,
            (unsigned long long)c->x[30]);
  c->x[0] = ok ? 1 : 0;
}

/* AddressSpaceAllocator::AllocateSpace(this, size, align): a host allocator
   over the region described by the allocator's own fields (base page at +8, end
   plus reserve pages at +0x10, reserve pages at +0x18). Returns the stack base
   (after the leading guard), as the SDK expects.

   The SDK uses this for thread stacks: it allocates a range, maps an alias
   stack there, and frees it again with UnmapMemory when the Thread object is
   destroyed.  A pure bump allocator therefore leaks the whole 63 MiB stack
   window over a long run (BOTW creates and joins threads continuously), so
   UnmapMemory returns the range to a per-allocator free list, exactly as the
   kernel's memory map would. */
#define AS_MAX 8
#define AS_FREE_MAX 64
typedef struct {
  uint64_t key, base, end, resv, next;
  unsigned nfree;
  uint64_t fl[AS_FREE_MAX][2];
} AsAlloc;
static AsAlloc g_as[AS_MAX];

static void as_free_block(AsAlloc *a, uint64_t s, uint64_t e) {
  if (a->nfree >= AS_FREE_MAX) return; /* leak rather than corrupt */
  unsigned i = a->nfree++;
  a->fl[i][0] = s; a->fl[i][1] = e;
  while (i > 0 && a->fl[i - 1][0] > a->fl[i][0]) { /* insertion sort */
    uint64_t t0 = a->fl[i - 1][0], t1 = a->fl[i - 1][1];
    a->fl[i - 1][0] = a->fl[i][0]; a->fl[i - 1][1] = a->fl[i][1];
    a->fl[i][0] = t0; a->fl[i][1] = t1;
    i--;
  }
  unsigned j = 0;
  for (unsigned k = 1; k < a->nfree; k++) {
    if (a->fl[k][0] <= a->fl[j][1]) {
      if (a->fl[k][1] > a->fl[j][1]) a->fl[j][1] = a->fl[k][1];
    } else {
      a->fl[++j][0] = a->fl[k][0]; a->fl[j][1] = a->fl[k][1];
    }
  }
  a->nfree = j + 1;
}

/* Return [dst, dst+msize) to the allocator that owns it (called when the guest
   unmaps an alias stack). */
void nx_free_space(uint64_t dst, uint64_t msize) {
  for (int i = 0; i < AS_MAX; i++) {
    AsAlloc *a = &g_as[i];
    if (!a->key || dst < a->base + a->resv) continue;
    uint64_t cand = dst - a->resv;
    uint64_t need = msize + 2 * a->resv;
    if (cand + need <= a->end) { as_free_block(a, cand, cand + need); return; }
  }
}

static void nx_alloc_space(Ctx *c) {
  uint64_t th = c->x[0], size = c->x[1], align = c->x[2] ? c->x[2] : 0x1000;
  AsAlloc *a = NULL;
  for (int i = 0; i < AS_MAX; i++) if (g_as[i].key == th) { a = &g_as[i]; break; }
  if (!a) {
    for (int i = 0; i < AS_MAX; i++) if (!g_as[i].key) {
      uint64_t base = nx_ld64(c, th + 8) << 12;
      uint64_t endp = nx_ld64(c, th + 0x10) << 12;
      uint64_t resv = nx_ld64(c, th + 0x18) << 12;
      g_as[i].key = th;
      g_as[i].base = base;
      g_as[i].end = endp >= resv ? endp - resv : base;
      g_as[i].resv = resv;
      g_as[i].next = base + resv;
      a = &g_as[i];
      break;
    }
  }
  if (!a) { c->x[0] = 0; return; }
  if (align < 0x1000) align = 0x1000;
  uint64_t need = size + 2 * a->resv;
  uint64_t cand = 0;
  int used_free = 0;
  for (unsigned i = 0; i < a->nfree; i++) {
    uint64_t s = a->fl[i][0], e = a->fl[i][1];
    uint64_t fc = (s + align - 1) & ~(align - 1);
    if (fc + need > e) continue;
    cand = fc;
    used_free = 1;
    if (cand + need < e) {
      a->fl[i][0] = cand + need;
    } else {
      a->fl[i][0] = a->fl[a->nfree - 1][0];
      a->fl[i][1] = a->fl[a->nfree - 1][1];
      a->nfree--;
    }
    break;
  }
  if (!used_free) {
    cand = (a->next + align - 1) & ~(align - 1);
    if (cand + need > a->end) {
      static unsigned af; if (af++ < 8) fprintf(stderr, "[as] AllocateSpace exhausted base=%#llx end=%#llx next=%#llx size=%#llx free=%u\n",
                                                 (unsigned long long)a->base, (unsigned long long)a->end,
                                                 (unsigned long long)a->next, (unsigned long long)size, a->nfree);
      c->x[0] = 0; return;
    }
    a->next = cand + need;
  }
  c->x[0] = cand + a->resv;
  { static unsigned al; if (al++ < 40) fprintf(stderr, "[as] AllocateSpace this=%#llx size=%#llx align=%#llx base=%#llx end=%#llx%s -> %#llx\n",
                                               (unsigned long long)th, (unsigned long long)size,
                                               (unsigned long long)align, (unsigned long long)a->base,
                                               (unsigned long long)a->end,
                                               used_free ? " (reuse)" : "",
                                               (unsigned long long)c->x[0]); }
}
static uint64_t g_rng;
static void nx_rng_u64(Ctx *c) {
  uint64_t x = g_rng;
  if (!x) x = g_rng = nx_read_counter() * 0x9E3779B97F4A7C15ull ^ 0x5DEECE66Dull;
  x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
  g_rng = x;
  c->x[0] = x * 2685821657736338717ull;
  { static unsigned rl; if (rl++ < 8) fprintf(stderr, "[rng] %#llx\n", (unsigned long long)c->x[0]); }
}
static void ret1(Ctx *c) { c->x[0] = 1; }

/* nn::os TLS slots.  The SDK implementation reads a per-thread manager pointer
   from [[tpidrro_el0]+0x1f8]; Horizon's loader/kernel provides it, but our HLE
   boot and guest threads start with a bare TLS page, so the pointer is null and
   every slot reads as zero (the heap's current memory resource disappears,
   leaving containers with capacity 0).  Keep the slot array host-side, keyed by
   the thread's TLS base.  TlsSlot is a byte; the SDK allocates 0..15. */
/* The guest creates well over a thousand threads per session and never
   recycles a TLS page, so a fixed 24-entry table exhausts after the first 24
   distinct tpidrro_el0 bases and every later thread's GetTlsValue returns 0.
   Use an open-addressed table keyed by the TLS base instead. */
#define NX_TLS_THREADS 16384
#define NX_TLS_SLOTS 256
typedef struct { uint64_t base; uint64_t v[NX_TLS_SLOTS]; } NxTlsEnt;
static NxTlsEnt g_tls[NX_TLS_THREADS];
static volatile int g_tls_lock;
static unsigned g_tls_trace;
static uint64_t *nx_tls_slot(Ctx *c, uint32_t slot) {
  uint64_t base = c->tpidrro_el0 ? c->tpidrro_el0 : (0x8000000000000000ull | nx_host_tid());
  uint32_t i = (uint32_t)((base * 0x9E3779B97F4A7C15ull) >> 32) & (NX_TLS_THREADS - 1);
  uint32_t k = NX_TLS_THREADS;
  while (__atomic_exchange_n(&g_tls_lock, 1, __ATOMIC_ACQUIRE)) { }
  for (uint32_t n = 0; n < NX_TLS_THREADS; n++) {
    uint32_t j = (i + n) & (NX_TLS_THREADS - 1);
    if (g_tls[j].base == base) { k = j; break; }
    if (!g_tls[j].base && base) { g_tls[j].base = base; k = j; break; }
  }
  __atomic_store_n(&g_tls_lock, 0, __ATOMIC_RELEASE);
  if (k == NX_TLS_THREADS) {
    unsigned n = __atomic_fetch_add(&g_tls_trace, 1, __ATOMIC_RELAXED);
    if (n < 20) fprintf(stderr, "[tls] FULL base=%#llx slot=%u tid=%u\n",
                        (unsigned long long)base, slot, nx_host_tid());
    return NULL;
  }
  return &g_tls[k].v[slot & (NX_TLS_SLOTS - 1)];
}
/* A joined guest thread's TLS page may be assigned to a new thread.
   The SDK slots live outside that page: clearing guest memory alone leaves
   stale current-heap/worker-context pointers visible to the next owner.
   Call only before dispatch, after the previous owner has joined. */
void nx_tls_reset(uint64_t base) {
  if (!base) return;
  /* Reuse the same keyed lookup as SDK Get/Set, including its table lock.
     The caller exclusively owns this base; other live bases remain intact. */
  Ctx owner = {0}; owner.tpidrro_el0 = base;
  uint64_t *values = nx_tls_slot(&owner, 0);
  if (!values) return; /* Lookup already reports bounded table-exhaustion logs. */
  unsigned occupied = 0;
  for (unsigned slot = 0; slot < NX_TLS_SLOTS; slot++)
    occupied += values[slot] != 0;
  /* No live owner can read these slots until dispatch starts. The table
     entry and key stay allocated, so concurrent lookups of other bases are safe. */
  memset(values, 0, NX_TLS_SLOTS * sizeof(*values));
  if (occupied) {
    /* Reuse can occur thousands of times; report only the first dirty resets. */
    static unsigned reported;
    unsigned n = __atomic_fetch_add(&reported, 1, __ATOMIC_RELAXED);
    if (n < 16)
      fprintf(stderr, "[tls] reset base=%#llx cleared_slots=%u tid=%u\n",
              (unsigned long long)base, occupied, nx_host_tid());
  }
}
static void nx_tls_get(Ctx *c) {
  uint32_t slot = (uint32_t)c->x[0];
  uint64_t *v = nx_tls_slot(c, slot);
  c->x[0] = v ? *v : 0;
  { unsigned n = __atomic_fetch_add(&g_tls_trace, 1, __ATOMIC_RELAXED);
    int hot = (c->x[30] >= 0x2bf8000ull && c->x[30] < 0x2bf9000ull) ||
              (c->x[30] >= 0x2c4c900ull && c->x[30] < 0x2c4ca00ull);
    if ((v == NULL || hot) && n < 400)
      fprintf(stderr, "[tls] get slot=%u v=%#llx null=%d base=%#llx lr=%#llx tid=%u\n",
        slot, (unsigned long long)c->x[0], v == NULL, (unsigned long long)c->tpidrro_el0,
        (unsigned long long)c->x[30], nx_host_tid()); }
}
static void nx_tls_set(Ctx *c) {
  uint32_t slot = (uint32_t)c->x[0];
  uint64_t *v = nx_tls_slot(c, slot);
  if (v) *v = c->x[1];
  { static unsigned st; unsigned n = __atomic_fetch_add(&st, 1, __ATOMIC_RELAXED);
    int inst = c->x[30] >= 0x1e54380ull && c->x[30] < 0x1e54400ull;
    if ((inst || !v) && n < 240)
      fprintf(stderr, "[tls] set slot=%u val=%#llx null=%d base=%#llx lr=%#llx tid=%u\n",
        slot, (unsigned long long)c->x[1], v == NULL, (unsigned long long)c->tpidrro_el0,
        (unsigned long long)c->x[30], nx_host_tid()); }
  c->x[0] = 0;
}
static void nx_tls_alloc(Ctx *c) {
  static uint32_t next_slot;
  uint32_t slot = next_slot++;
  if (c->x[0]) nx_st32(c, c->x[0], slot);
  c->x[0] = 0;
}
static void nx_tls_free(Ctx *c) { c->x[0] = 0; }

/* TEMP DEBUG: trace nn::os::InitializeLightEvent so the event the boot thread
   parks on (0xa06e35d8 at the stall) can be attributed to its creator. The
   function is a 12-instruction leaf: word=signaled?2:0, autoClear=(mode==1),
   pad=0, initialized=1. */
static void nx_light_event_init(Ctx *c) {
  uint64_t ev = c->x[0];
  uint32_t signaled = (uint32_t)c->x[1], mode = (uint32_t)c->x[2];
  nx_st64(c, ev, signaled & 1 ? 2u : 0u);
  nx_st8(c, ev + 4, mode == 1 ? 1 : 0);
  nx_st32(c, ev + 8, 0);
  nx_st8(c, ev + 5, 1);
  { static unsigned n;
    if (n++ < 400)
      fprintf(stderr, "[evi] ev=%#llx sig=%u mode=%u lr=%#llx tid=%u sp=%#llx\n",
              (unsigned long long)ev, signaled, mode,
              (unsigned long long)c->x[30], nx_host_tid(),
              (unsigned long long)c->sp); }
  c->x[0] = 0;
}
static void ret_mode(Ctx *c) { c->x[0] = 1; }              /* Docked */static void ret_perf(Ctx *c) { c->x[0] = 0; }
static void ret_user(Ctx *c) { c->x[0] = 1; }
static void ret_lang(Ctx *c) { c->x[0] = 0x53552d6e65ull; } /* "en-US" */
static void ret_prog(Ctx *c) { c->x[0] = 0; }
static void vol_balance(Ctx *c) {
  if (c->x[0]) nx_st32(c, c->x[0], 0x3f800000u);
  if (c->x[1]) nx_st32(c, c->x[1], 0x3f800000u);
  c->x[0] = 0;
}
static void finish_logo(Ctx *c) {
  { static unsigned n; if (n++ < 4)
      fprintf(stderr, "[oe] FinishStartupLogo lr=%#llx tid=%u\n",
              (unsigned long long)c->x[30], nx_host_tid()); }
  c->x[0] = 0;
}
/* nn::oe::FocusState is 1=InFocus, 2=OutOfFocus, 3=Background. The SDK's real
   implementation asks am's ICommonStateGetter over IPC, which this runtime does
   not mount; the resulting failed call leaves the state undefined and the game
   treats itself as out of focus (no input, no progression). The host window is
   always focused, so report InFocus directly. */
static void focus_state(Ctx *c) {
  static unsigned n;
  if (n++ < 8)
    fprintf(stderr, "[oe] GetCurrentFocusState -> InFocus (lr=%#llx tid=%u)\n",
            (unsigned long long)c->x[30], nx_host_tid());
  c->x[0] = 1;
}
static void stack_info(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  if (c->x[1]) nx_st64(c, c->x[1], 0);
  c->x[0] = 0;
}
static void write0_bool(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }
static void pctl_flags(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }

#define SDK(a) (0x04000000ull + (a))
extern void nx_fs_query_rom_cache(Ctx *);
extern void nx_fs_query_aoc_cache(Ctx *);
extern void nx_fs_mount_rom(Ctx *);
extern void nx_fs_mount_aoc(Ctx *);
extern void nx_fs_can_mount(Ctx *);
extern void nx_fs_commit(Ctx *);
extern void nx_fs_mount_vfs(Ctx *);
extern void nx_fs_unmount(Ctx *);
extern void nx_fs_mount_save(Ctx *);
extern void nx_fs_is_mounted(Ctx *);
extern void nx_fs_open(Ctx *);
extern void nx_fs_get_size(Ctx *);
extern void nx_fs_read(Ctx *);
extern void nx_fs_read_out(Ctx *);
extern void nx_fs_read_opt(Ctx *);
extern void nx_fs_read_opt_out(Ctx *);
extern void nx_fs_write(Ctx *);
extern void nx_fs_set_size(Ctx *);
extern void nx_fs_flush(Ctx *);
extern void nx_fs_close(Ctx *);
extern void nx_fs_entry_type(Ctx *);
extern void nx_fs_create_file(Ctx *);
extern void nx_fs_delete_file(Ctx *);
extern void nx_fs_rename_file(Ctx *);
extern void nx_fs_create_dir(Ctx *);
extern void nx_fs_delete_dir(Ctx *);
extern void nx_fs_open_dir(Ctx *);
extern void nx_fs_read_dir(Ctx *);
extern void nx_fs_close_dir(Ctx *);
extern void nx_fs_dir_count(Ctx *);
extern void nx_fs_space(Ctx *);
extern void nx_fs_is_save_existing(Ctx *);
extern void nx_fs_is_save_existing_bool(Ctx *);
extern void nx_fs_save_data_size(Ctx *);
extern void nx_fs_save_data_size_max(Ctx *);
extern void nx_fs_ok(Ctx *);
extern void nx_fs_noop_out0(Ctx *);
extern void nx_fs_allocator(Ctx *);
extern void nx_fs_fs_context_get(Ctx *);
extern void nx_fs_fs_context_set(Ctx *);

extern void nx_vi_initialize(Ctx *);
extern void nx_vi_finalize(Ctx *);
extern void nx_vi_open_default_display(Ctx *);
extern void nx_vi_create_layer(Ctx *);
extern void nx_vi_get_native_window(Ctx *);
extern void nx_vi_scaling_mode(Ctx *);
extern void nx_vi_ok(Ctx *);
extern void nx_vi_vsync_event(Ctx *);

extern void nx_hid_ok(Ctx *);
extern void nx_hid_initialize_npad(Ctx *);
extern void nx_hid_style(Ctx *);
extern void nx_hid_npad_states(Ctx *);
extern void nx_hid_zero_out(Ctx *);

extern void nx_nvn_bootstrap(Ctx *);
extern int nx_nvn_call(Ctx *c, uint64_t a);

extern void nx_account_initialize(Ctx *);
extern void nx_account_open_preselected(Ctx *);
extern void nx_account_get_user_id(Ctx *);
extern void nx_account_list_users(Ctx *);

static const Ov ovs[] = {
  { SDK(0x322da0), ret_mode },  /* oe::GetOperationMode */
  { SDK(0x323270), ret_lang },  /* oe::GetDesiredLanguage */
  { SDK(0x322e00), ret_perf },  /* oe::GetPerformanceMode */
  { SDK(0x322e60), ret0 },      /* oe::SetCpuBoostMode */
  { SDK(0x322920), vol_balance }, /* oe::GetExpectedVolumeBalance */
  { SDK(0x3228b0), ret0 },      /* oe::SetExpectedVolumeBalance */
  { SDK(0x321970), finish_logo }, /* oe::FinishStartupLogo */
  { SDK(0x322c20), focus_state }, /* oe::GetCurrentFocusState -> InFocus */
  { SDK(0x3226d0), ret0 },        /* oe::SetFocusHandlingMode */
  { SDK(0x322b50), ret0 },        /* oe::SetFocusHandlingModeForDebug */
  { SDK(0x55520), ret_user },   /* am::GetAppletResourceUserId */
  { SDK(0x7e360), ret_prog },   /* applet::GetPreviousProgramIndex */
  { SDK(0x332e30), ret0 },      /* pctl::detail::ipc::InitializeIpcSessionIfNeeded */
  { SDK(0x3334c0), ret0 },      /* pctl::detail::ipc::InitializeWatcherIpcSessionIfNeeded */
  { SDK(0x331640), ret0 },      /* pctl::GetPlayTimerRemainingTime */
  { SDK(0x331450), ret0 },      /* pctl::IsRestrictedSystemSettingsEntered */
  { SDK(0x3304a0), pctl_flags },/* pctl::IsAllFeaturesDisabled(bool*) */
  { SDK(0x34e260), pctl_flags },/* settings::detail::GetPctlReadyFlag(bool*) */
  { SDK(0x2ba410), ret1 },      /* nn::lm logging shim (bypass) */
  { SDK(0x1814c0), ret0 },      /* diag::InitializeApplicationAbortObserver (optional) */
  { SDK(0x3245f0), stack_info },/* os::GetCurrentStackInfo (debug info only) */
  { SDK(0x324a80), nx_light_event_init }, /* os::InitializeLightEvent (trace) */
  { SDK(0x2122d0), nx_fs_query_rom_cache }, { SDK(0x2123f0), nx_fs_query_rom_cache },
  { SDK(0x212510), nx_fs_query_rom_cache },
  { SDK(0x2264e0), nx_fs_query_aoc_cache },
  { SDK(0x212640), nx_fs_mount_rom }, { SDK(0x2127d0), nx_fs_mount_rom },
  { SDK(0x212960), nx_fs_mount_rom },
  { SDK(0x226710), nx_fs_mount_aoc },
  { SDK(0x212b00), nx_fs_can_mount }, { SDK(0x212ba0), nx_fs_can_mount },
  { SDK(0x212c50), nx_fs_can_mount },
  { SDK(0x1f2700), nx_fs_open },
  { SDK(0x1f15a0), nx_fs_get_size }, { SDK(0x1f0f50), nx_fs_close },
  { SDK(0x1f11a0), nx_fs_read }, { SDK(0x1f11d0), nx_fs_read_out },
  { SDK(0x1f0fe0), nx_fs_read_opt }, { SDK(0x1f1100), nx_fs_read_opt_out },
  { SDK(0x1f1270), nx_fs_write }, { SDK(0x1f14a0), nx_fs_set_size },
  { SDK(0x1f13b0), nx_fs_flush },
  { SDK(0x1f2550), nx_fs_entry_type },
  { SDK(0x1f17b0), nx_fs_create_file }, { SDK(0x1f4400), nx_fs_create_file },
  { SDK(0x1f17d0), nx_fs_delete_file }, { SDK(0x1f1ff0), nx_fs_rename_file },
  { SDK(0x1f1970), nx_fs_create_dir }, { SDK(0x1f1cb0), nx_fs_delete_dir },
  { SDK(0x1f45c0), nx_fs_space },
  { SDK(0x1f2a10), nx_fs_open_dir }, { SDK(0x1f0da0), nx_fs_read_dir },
  { SDK(0x1f0d10), nx_fs_close_dir }, { SDK(0x1f0eb0), nx_fs_dir_count },
  { SDK(0x1f2c30), nx_fs_commit }, { SDK(0x1f2e00), nx_fs_commit },
  { SDK(0x1f2de0), nx_fs_commit },
  { SDK(0x1f07d0), nx_fs_unmount },
  { SDK(0x213ba0), nx_fs_mount_vfs },  /* MountTemporaryStorage */
  { SDK(0x2284d0), nx_fs_mount_save }, { SDK(0x228510), nx_fs_mount_save },
  { SDK(0x228550), nx_fs_mount_save },
  { SDK(0x213680), nx_fs_mount_save }, { SDK(0x2137a0), nx_fs_mount_save },
  { SDK(0x2138f0), nx_fs_mount_save }, { SDK(0x214330), nx_fs_mount_save },
  { SDK(0x2147c0), nx_fs_mount_save },
  { SDK(0x213cd0), nx_fs_mount_vfs }, { SDK(0x213e00), nx_fs_mount_vfs },
  { SDK(0x213f40), nx_fs_mount_vfs }, { SDK(0x214190), nx_fs_mount_vfs },
  { SDK(0x216280), nx_fs_ok }, { SDK(0x2164c0), nx_fs_ok },
  { SDK(0x2164f0), nx_fs_ok }, { SDK(0x228c50), nx_fs_ok },
  { SDK(0x218680), nx_fs_ok }, { SDK(0x218980), nx_fs_noop_out0 },
  { SDK(0x218ae0), nx_fs_ok }, { SDK(0x218ce0), nx_fs_ok },
  { SDK(0x228590), nx_fs_is_save_existing_bool }, { SDK(0x228610), nx_fs_is_save_existing },
  { SDK(0x228730), nx_fs_is_save_existing }, { SDK(0x2287c0), nx_fs_is_save_existing },
  { SDK(0x2288f0), nx_fs_ok },       /* EnsureSaveData */
  { SDK(0x228b00), nx_fs_save_data_size },
  { SDK(0x216990), nx_fs_ok }, { SDK(0x2289f0), nx_fs_ok }, /* ExtendSaveData */
  { SDK(0x20feb0), nx_fs_allocator }, { SDK(0x211080), nx_fs_ok },
  { SDK(0x1e6900), nx_fs_fs_context_get }, { SDK(0x1e6980), nx_fs_fs_context_set },
  /* nn::vi: display/compositor is host-owned; objects are static. */
  { SDK(0x3a39b0), nx_vi_initialize }, { SDK(0x3a44b0), nx_vi_finalize },
  { SDK(0x3a42d0), nx_vi_initialize }, { SDK(0x3a48d0), nx_vi_finalize },
  { SDK(0x3aaa20), nx_vi_open_default_display }, { SDK(0x3aaa40), nx_vi_open_default_display },
  { SDK(0x3add80), nx_vi_create_layer }, { SDK(0x3addd0), nx_vi_create_layer },
  { SDK(0x3addf0), nx_vi_create_layer }, { SDK(0x3ae2f0), nx_vi_create_layer },
  { SDK(0x3ae620), nx_vi_create_layer },
  { SDK(0x3ae260), nx_vi_get_native_window },
  { SDK(0x3ae1b0), nx_vi_scaling_mode }, { SDK(0x3ae1c0), nx_vi_ok },
  { SDK(0x3ae340), nx_vi_ok }, { SDK(0x3ae3c0), nx_vi_ok }, { SDK(0x3ae440), nx_vi_ok },
  { SDK(0x3ae540), nx_vi_ok }, { SDK(0x3ae5b0), nx_vi_ok }, { SDK(0x3ae680), nx_vi_ok },
  { SDK(0x3ae6f0), nx_vi_ok },
  { SDK(0x3ab140), nx_vi_ok }, { SDK(0x3ab220), nx_vi_ok }, { SDK(0x3aa8f0), nx_vi_ok },
  { SDK(0x3aad10), nx_vi_vsync_event }, { SDK(0x3ab3e0), nx_vi_vsync_event },
  { SDK(0x3ab290), nx_vi_vsync_event }, { SDK(0x3ab4a0), nx_vi_vsync_event },
  /* nn::hid: one host controller, no shared memory / motion hardware. */
  { SDK(0x246c30), nx_hid_initialize_npad },
  { SDK(0x246d70), nx_hid_ok }, { SDK(0x246c80), nx_hid_ok },
  { SDK(0x246e10), nx_hid_style },
  { SDK(0x247bc0), nx_hid_npad_states }, { SDK(0x247c80), nx_hid_npad_states },
  { SDK(0x2482f0), nx_hid_npad_states }, { SDK(0x2483b0), nx_hid_npad_states },
  { SDK(0x248470), nx_hid_npad_states },
  { SDK(0x248010), nx_hid_ok }, { SDK(0x247ef0), nx_hid_ok },
  { SDK(0x24c570), nx_hid_ok }, { SDK(0x24c460), nx_hid_ok },
  { SDK(0x24c4a0), nx_hid_ok },
  { SDK(0x2497e0), nx_hid_ok }, { SDK(0x249780), nx_hid_ok },
  { SDK(0x249d30), nx_hid_ok }, { SDK(0x249bf0), nx_hid_ok },
  { SDK(0x243970), nx_hid_ok }, { SDK(0x2439c0), nx_hid_ok },
  { SDK(0x243a10), nx_hid_ok }, { SDK(0x243a30), nx_hid_ok },
  { SDK(0x243a80), nx_hid_ok }, { SDK(0x243b30), nx_hid_ok },
  { SDK(0x25b430), nx_hid_ok },
  /* NVN: take over nvnBootstrapLoader (sdk); entries live in the reserved range. */
  { SDK(0x442460), nx_nvn_bootstrap },
  /* nn::account: one local user. */
  { SDK(0x3b1f0), nx_account_initialize },
  { SDK(0x3c170), nx_account_open_preselected },
  { SDK(0x3c360), nx_account_get_user_id },
  { SDK(0x3b6e0), nx_account_list_users },
  /* nn::os system events run through the real lifted implementation: the
     kernel-event model in ipc.c backs svc 0x18, and services such as audren
     signal their event from the HLE. WaitSystemEvent is still a host-side
     immediate return (some bring-up events are never created, so the lifted
     dispatcher would take its abort path); TryWait reports signalled. */
  { SDK(0x325b60), ret0 }, { SDK(0x325ba0), ret1 }, { SDK(0x325b20), ret0 },
  { SDK(0x32c250), nx_rng_u64 },  /* RngManager::GenerateRandomU64: host entropy */
  { SDK(0x32c0b0), nx_alloc_space }, /* AddressSpaceAllocator::AllocateSpace */
  { SDK(0x32c1b0), nx_check_guard }, /* AddressSpaceAllocator::CheckGuardSpace */
  { SDK(0x780d0), nx_aoc_list },     /* nn::aoc::ListAddOnContent: no add-ons */
  { NX_HLE_NOP_ADDR, nx_hle_nop },
  { SDK(0x325ba0), ret1 }, { SDK(0x325b20), ret0 },
  /* nn::nfp (amiibo) has no reader here; its client would dereference a null
     service object during boot. Report a successful initialize and let the
     game continue (amiibo features stay unavailable). */
  { SDK(0x300370), ret0 }, /* nn::nfp::detail::Initialize */
  /* nn::os thread-local storage: see nx_tls_slot above. */
  { SDK(0x327ee0), nx_tls_alloc },  /* AllocateTlsSlot(TlsSlot*, dtor) */
  { SDK(0x327f60), nx_tls_free },   /* FreeTlsSlot(TlsSlot) */
  { SDK(0x327f80), nx_tls_get },    /* GetTlsValue(TlsSlot) */
  { SDK(0x327fa0), nx_tls_set },    /* SetTlsValue(TlsSlot, uintptr_t) */

  { SDK(0x322c80), ret0 },      /* oe::SetResumeNotificationEnabled */
  { SDK(0x322ce0), ret0 },      /* oe::SetOperationModeChangedNotificationEnabled */
  { SDK(0x322d40), ret0 },      /* oe::SetPerformanceModeChangedNotificationEnabled */
  { SDK(0x322e70), ret0 },      /* oe::TryPopLaunchParameter */
  { SDK(0x7b5f0), ret0 }, /* _ZN2nn6applet21SetOnAddLibraryAppletEPFvNS0_19LibraryAppletHandleEE */
  { SDK(0x7b600), ret0 }, /* _ZN2nn6applet24SetOnRemoveLibraryAppletEPFvNS0_19LibraryAppletHandleEE */
  { SDK(0x7b610), ret0 }, /* _ZN2nn6applet28SetCreatingSelfLibraryAppletEb */
  { SDK(0x7b620), ret0 }, /* _ZN2nn6applet19CreateLibraryAppletEPNS0_19LibraryAppletHandleENS0_8AppletIdENS0_ */
  { SDK(0x7b700), ret0 }, /* _ZN2nn6applet36CreateLibraryAppletHandleOnUnwindingENS_2sf13SharedPointerINS_2am */
  { SDK(0x7bad0), ret0 }, /* _ZN2nn6applet18GetLibraryAppletIdENS0_19LibraryAppletHandleE */
  { SDK(0x7bae0), ret0 }, /* _ZN2nn6applet20GetLibraryAppletModeENS0_19LibraryAppletHandleE */
  { SDK(0x7baf0), ret0 }, /* _ZN2nn6applet25SetStartLibraryAppletHookEPFbNS_2sf13SharedPointerINS_2am7service */
  { SDK(0x7bb00), ret0 }, /* _ZN2nn6applet18StartLibraryAppletENS0_19LibraryAppletHandleEPv */
  { SDK(0x7bc10), ret0 }, /* _ZN2nn6applet29StartLibraryAppletImmediatelyENS0_19LibraryAppletHandleEPv */
  { SDK(0x7be30), ret0 }, /* _ZN2nn6applet17JumpLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7bf30), ret0 }, /* _ZN2nn6applet25GetLibraryAppletExitEventENS0_19LibraryAppletHandleE */
  { SDK(0x7bf40), ret0 }, /* _ZN2nn6applet24RequestExitLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7bf90), ret0 }, /* _ZN2nn6applet35RequestExitLibraryAppletOrTerminateEPNS_2am7service15IAppletAcces */
  { SDK(0x7c0b0), ret0 }, /* _ZN2nn6applet42RequestExitLibraryAppletAndWaitOrTerminateENS0_19LibraryAppletHan */
  { SDK(0x7c0c0), ret0 }, /* _ZN2nn6applet31RequestExitLibraryAppletAndWaitENS0_19LibraryAppletHandleE */
  { SDK(0x7c0d0), ret0 }, /* _ZN2nn6applet21JoinLibraryAppletImplENS0_19LibraryAppletHandleE */
  { SDK(0x7c170), ret0 }, /* _ZN2nn6applet26GetLibraryAppletExitReasonENS0_19LibraryAppletHandleE */
  { SDK(0x7c180), ret0 }, /* _ZN2nn6applet17JoinLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7c250), ret0 }, /* _ZN2nn6applet18CloseLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7c2b0), ret0 }, /* _ZN2nn6applet15PushToInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE */
  { SDK(0x7c350), ret0 }, /* _ZN2nn6applet26PushToInteractiveInChannelENS0_19LibraryAppletHandleENS0_13Storag */
  { SDK(0x7c3f0), ret0 }, /* _ZN2nn6applet20TryPopFromOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHand */
  { SDK(0x7c4b0), ret0 }, /* _ZN2nn6applet31TryPopFromInteractiveOutChannelEPNS0_13StorageHandleENS0_19Librar */
  { SDK(0x7c570), ret0 }, /* _ZN2nn6applet36GetPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE */
  { SDK(0x7c630), ret0 }, /* _ZN2nn6applet37WaitPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE */
  { SDK(0x7c780), ret0 }, /* _ZN2nn6applet28TakeScreenShotOfCallerAppletEv */
  { SDK(0x7c7b0), ret0 }, /* _ZN2nn6applet49TakeScreenShotOfOwnLayerIntoLastApplicationBufferEb */
  { SDK(0x7c7f0), ret0 }, /* _ZN2nn6applet48TakeScreenShotOfOwnLayerIntoLastForegroundBufferEb */
  { SDK(0x7c830), ret0 }, /* _ZN2nn6applet46TakeScreenShotOfOwnLayerIntoCallerAppletBufferEb */
  { SDK(0x7c870), ret0 }, /* _ZN2nn6applet57TakeScreenShotOfOwnLayerIntoCallerAppletBufferImmediatelyEb */
  { SDK(0x7c8b0), ret0 }, /* _ZN2nn6applet30GetIndirectLayerConsumerHandleENS0_19LibraryAppletHandleE */
  { SDK(0x7c8c0), ret0 }, /* _ZN2nn6applet41SetOutOfFocusApplicationSuspendingEnabledENS0_19LibraryAppletHand */
  { SDK(0x7c920), ret0 }, /* _ZN2nn6applet26GetDesirableKeyboardLayoutEPj */
  { SDK(0x7ce80), ret0 }, /* _ZN2nn6applet23CreateLibraryAppletSelfENS_2sf13SharedPointerINS_2am7service26ILi */
  { SDK(0x7cf10), ret0 }, /* _ZN2nn6applet22CloseLibraryAppletSelfENS0_23LibraryAppletSelfHandleE */
  { SDK(0x7cf80), ret0 }, /* _ZN2nn6applet16UnpopToInChannelENS0_23LibraryAppletSelfHandleENS0_13StorageHandl */
  { SDK(0x7d020), ret0 }, /* _ZN2nn6applet19TryPopFromInChannelEPNS0_13StorageHandleENS0_23LibraryAppletSelfH */
  { SDK(0x7d0e0), ret0 }, /* _ZN2nn6applet30TryPopFromInteractiveInChannelEPNS0_13StorageHandleENS0_23Library */
  { SDK(0x7d1a0), ret0 }, /* _ZN2nn6applet35GetPopFromInteractiveInChannelEventENS0_23LibraryAppletSelfHandle */
  { SDK(0x7d260), ret0 }, /* _ZN2nn6applet16PushToOutChannelENS0_23LibraryAppletSelfHandleENS0_13StorageHandl */
  { SDK(0x7d300), ret0 }, /* _ZN2nn6applet27PushToInteractiveOutChannelENS0_23LibraryAppletSelfHandleENS0_13S */
  { SDK(0x7d3a0), ret0 }, /* _ZN2nn6applet18PushToContextStackENS0_23LibraryAppletSelfHandleENS0_13StorageHan */
  { SDK(0x7d440), ret0 }, /* _ZN2nn6applet22TryPopFromContextStackEPNS0_13StorageHandleENS0_23LibraryAppletSe */
  { SDK(0x7d500), ret0 }, /* _ZN2nn6applet30GetIndirectLayerProducerHandleENS0_23LibraryAppletSelfHandleE */
  { SDK(0x7d570), ret0 }, /* _ZN2nn6applet13CreateStorageEPNS0_13StorageHandleEm */
  { SDK(0x7d5f0), ret0 }, /* _ZN2nn6applet18CreateLargeStorageEPNS0_13StorageHandleEPvmb */
  { SDK(0x7d700), ret0 }, /* _ZN2nn6applet21CreateTransferStorageEPNS0_13StorageHandleEPvm */
  { SDK(0x7d810), ret0 }, /* _ZN2nn6applet14ReleaseStorageENS0_13StorageHandleE */
  { SDK(0x7d820), ret0 }, /* _ZN2nn6applet14GetStorageSizeENS0_13StorageHandleE */
  { SDK(0x7d8d0), ret0 }, /* _ZN2nn6applet14WriteToStorageENS0_13StorageHandleElPKvm */
  { SDK(0x7d9c0), ret0 }, /* _ZN2nn6applet15ReadFromStorageENS0_13StorageHandleElPvm */
  { SDK(0x7dab0), ret0 }, /* _ZN2nn6applet16MapHandleStorageEPPvPmNS0_13StorageHandleE */
  { SDK(0x7dd60), ret0 }, /* _ZN2nn6applet18UnmapHandleStorageENS0_13StorageHandleE */
  { SDK(0x7dee0), ret0 }, /* _ZN2nn6applet37TryPopFromApplicationParameterChannelEPNS0_13StorageHandleENS0_19 */
  { SDK(0x7dfa0), ret0 }, /* _ZN2nn6applet28RequestToRelaunchApplicationENS0_13StorageHandleE */
  { SDK(0x7dfb0), ret0 }, /* _ZN2nn6applet26RequestToLaunchApplicationENS_3ncm13ApplicationIdENS0_13StorageHa */
  { SDK(0x7e0a0), ret0 }, /* _ZN2nn6applet34RequestToLaunchApplicationForQuestENS_3ncm13ApplicationIdENS0_13S */
  { SDK(0x7e170), ret0 }, /* _ZN2nn6applet26SetDesirableKeyboardLayoutEj */
  { SDK(0x7e230), ret0 }, /* _ZN2nn6applet14RestartProgramENS0_13StorageHandleE */
  { SDK(0x7e330), ret0 }, /* _ZN2nn6applet14ExecuteProgramEhNS0_13StorageHandleE */
  { SDK(0x7e3c0), ret0 }, /* _ZN2nn6applet41JumpToSubApplicationProgramForDevelopmentENS_3ncm13ApplicationIdE */
  { SDK(0x7e400), ret0 }, /* _ZN2nn6applet26PushToSystemGeneralChannelENS0_13StorageHandleE */
  { SDK(0x7e4a0), ret0 }, /* _ZN2nn6applet19BeginVrModeInternalEv */
  { SDK(0x7e500), ret0 }, /* _ZN2nn6applet17EndVrModeInternalEv */
  { SDK(0x7e560), ret0 }, /* _ZN2nn6applet35OverrideAutoSleepTimeAndDimmingTimeEiiii */
  { SDK(0x7e5e0), ret0 }, /* _ZN2nn6applet21SetMediaPlaybackStateEb */
  { SDK(0x7e640), ret0 }, /* _ZN2nn6applet26SetInputDetectionSourceSetEj */
  { SDK(0x7e6a0), ret0 }, /* _ZN2nn6applet29BeginAutoSleepDisabledSectionEv */
  { SDK(0x7e720), ret0 }, /* _ZN2nn6applet27EndAutoSleepDisabledSectionEv */
  { SDK(0x7e7b0), ret0 }, /* _ZN2nn6applet19IsAutoSleepDisabledEv */
  { SDK(0x7e820), ret0 }, /* _ZN2nn6applet23SetWirelessPriorityModeENS0_20WirelessPriorityModeE */
  { SDK(0x321760), ret0 }, /* _ZN2nn2oe10InitializeEv */
  { SDK(0x3217b0), ret0 }, /* _ZN2nn2oe35BeginBlockingHomeButtonShortPressedENS_8TimeSpanE */
  { SDK(0x321810), ret0 }, /* _ZN2nn2oe35BeginBlockingHomeButtonShortPressedEv */
  { SDK(0x321870), ret0 }, /* _ZN2nn2oe33EndBlockingHomeButtonShortPressedEv */
  { SDK(0x3218c0), ret0 }, /* _ZN2nn2oe23BeginBlockingHomeButtonEv */
  { SDK(0x321920), ret0 }, /* _ZN2nn2oe21EndBlockingHomeButtonEv */
  { SDK(0x3219d0), ret0 }, /* _ZN2nn2oe20NotifyRunningForTestEv */
  { SDK(0x321a30), ret0 }, /* _ZN2nn2oe38BeginHandlingCaptureButtonShortPressedEv */
  { SDK(0x321a90), ret0 }, /* _ZN2nn2oe36EndHandlingCaptureButtonShortPressedEv */
  { SDK(0x321af0), ret0 }, /* _ZN2nn2oe28RequestToRelaunchApplicationEv */
  { SDK(0x321b00), ret0 }, /* _ZN2nn2oe23SetWirelessPriorityModeENS0_20WirelessPriorityModeE */
  { SDK(0x321b40), ret0 }, /* _ZN2nn2oe28GetLaunchStorageInfoForDebugEPNS0_25LaunchStorageInfoForDebugE */
  { SDK(0x321c20), ret0 }, /* _ZN2nn2oe34EnableAllThreadDumpOnCrashForDebugEb */
  { SDK(0x321c80), ret0 }, /* _ZN2nn2oe27GetDefaultDisplayResolutionEPiS1_ */
  { SDK(0x321cf0), ret0 }, /* _ZN2nn2oe38GetDefaultDisplayResolutionChangeEventEPNS_2os11SystemEventE */
  { SDK(0x321d90), ret0 }, /* _ZN2nn2oe26GetHdcpAuthenticationStateEv */
  { SDK(0x321df0), ret0 }, /* _ZN2nn2oe37GetHdcpAuthenticationStateChangeEventEPNS_2os11SystemEventE */
  { SDK(0x321e90), ret0 }, /* _ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb */
  { SDK(0x321ef0), ret0 }, /* _ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb */
  { SDK(0x321f50), ret0 }, /* _ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv */
  { SDK(0x321fb0), ret0 }, /* _ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv */
  { SDK(0x322030), ret0 }, /* _ZN2nn2oe18ReportUserIsActiveEv */
  { SDK(0x322080), ret0 }, /* _ZN2nn2oe26ReportUserIsActiveInternalEv */
  { SDK(0x3220d0), ret0 }, /* _ZN2nn2oe25BeginMediaPlaybackSectionEv */
  { SDK(0x322150), ret0 }, /* _ZN2nn2oe23EndMediaPlaybackSectionEv */
  { SDK(0x3221e0), ret0 }, /* _ZN2nn2oe29BeginAutoSleepDisabledSectionEv */
  { SDK(0x3221f0), ret0 }, /* _ZN2nn2oe27EndAutoSleepDisabledSectionEv */
  { SDK(0x322200), ret0 }, /* _ZN2nn2oe19IsAutoSleepDisabledEv */
  { SDK(0x322220), ret0 }, /* _ZN2nn2oe24IsInStoreDemoModeEnabledEv */
  { SDK(0x322230), ret0 }, /* _ZN2nn2oe27SetPerformanceConfigurationEi */
  { SDK(0x322260), ret0 }, /* _ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi */
  { SDK(0x3223c0), ret0 }, /* _ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE */
  { SDK(0x322500), ret0 }, /* _ZN2nn2oe21IsCpuOverclockEnabledEv */
  { SDK(0x322510), ret0 }, /* _ZN2nn2oe16InitializeAppletEv */
  { SDK(0x3226d0), ret0 }, /* _ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE */
  { SDK(0x322840), ret0 }, /* _ZN2nn2oe22GetNotificationMessageEv */
  { SDK(0x3229b0), ret0 }, /* _ZN2nn2oe21SetExpectedThemeColorENS0_14ThemeColorTypeE */
  { SDK(0x3229f0), ret0 }, /* _ZN2nn2oe30SetExpectedThemeColorForSystemENS0_14ThemeColorTypeE */
  { SDK(0x322a00), ret0 }, /* _ZN2nn2oe21GetExpectedThemeColorEv */
  { SDK(0x322a10), ret0 }, /* _ZN2nn2oe20GetDefaultThemeColorEv */
  { SDK(0x322a20), ret0 }, /* _ZN2nn2oe22PopNotificationMessageEv */
  { SDK(0x322aa0), ret0 }, /* _ZN2nn2oe25TryPopNotificationMessageEPj */
  { SDK(0x322b40), ret0 }, /* _ZN2nn2oe27GetNotificationMessageEventEv */
  { SDK(0x322b50), ret0 }, /* _ZN2nn2oe28SetFocusHandlingModeForDebugEbbbb */
  { SDK(0x322f20), ret0 }, /* _ZN2nn2oe31EnterExitRequestHandlingSectionEv */
  { SDK(0x322fa0), ret0 }, /* _ZN2nn2oe31LeaveExitRequestHandlingSectionEv */
  { SDK(0x323020), ret0 }, /* _ZN2nn2oe15ExitApplicationEv */
  { SDK(0x323090), ret0 }, /* _ZN2nn2oe41ExitApplicationAndGoBackToInStoreDemoMenuEv */
  { SDK(0x323160), ret0 }, /* _ZN2nn2oe25GetProgramTotalActiveTimeEv */
  { SDK(0x3232d0), ret0 }, /* _ZN2nn2oe17GetDisplayVersionEPNS0_14DisplayVersionE */
  { SDK(0x323330), ret0 }, /* _ZN2nn2oe13GetRegionCodeEv */
  { SDK(0x323360), ret0 }, /* _ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE */
  { SDK(0x3233c0), ret0 }, /* _ZN2nn2oe17RequestToShutdownEv */
  { SDK(0x323420), ret0 }, /* _ZN2nn2oe15RequestToRebootEv */
  { SDK(0x323480), ret0 }, /* _ZN2nn2oe23EnableGamePlayRecordingEPvm */
  { SDK(0x323580), ret0 }, /* _ZN2nn2oe28IsGamePlayRecordingSupportedEv */
  { SDK(0x3235e0), ret0 }, /* _ZN2nn2oe24RestartGamePlayRecordingEv */
  { SDK(0x323640), ret0 }, /* _ZN2nn2oe15EnableRecordingEv */
  { SDK(0x3236a0), ret0 }, /* _ZN2nn2oe22PauseGamePlayRecordingEv */
  { SDK(0x323700), ret0 }, /* _ZN2nn2oe16DisableRecordingEv */
  { SDK(0x323760), ret0 }, /* _ZN2nn2oe30RequestToSaveRecordingForDebugEv */
  { SDK(0x3237b0), ret0 }, /* _ZN2nn2oe29SaveGamePlayRecordingForDebugENS_8TimeSpanE */
  { SDK(0x3238c0), ret0 }, /* _ZN2nn2oe17DisableScreenShotEv */
  { SDK(0x323930), ret0 }, /* _ZN2nn2oe16EnableScreenShotEv */
  { SDK(0x3239a0), ret0 }, /* _ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE */
  { SDK(0x323a10), ret0 }, /* _ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE */
  { SDK(0x323a80), ret0 }, /* _ZN2nn2oe30InitializeCopyrightFrameBufferEPvm */
  { SDK(0x323b70), ret0 }, /* _ZN2nn2oe17SetCopyrightImageEPKvmiiiiNS0_16WindowOriginModeE */
  { SDK(0x323c10), ret0 }, /* _ZN2nn2oe22SetCopyrightVisibilityEb */
  { SDK(0x323c70), ret0 }, /* _ZN2nn2oe33EnableAlbumImageTakenNotificationEv */
  { SDK(0x323cd0), ret0 }, /* _ZN2nn2oe34DisableAlbumImageTakenNotificationEv */
  { SDK(0x323d30), ret0 }, /* _ZN2nn2oe21SwitchLcdBacklightOffEv */
  { SDK(0x323d90), ret0 }, /* _ZN2nn2oe20SwitchLcdBacklightOnEv */
  { SDK(0x323df0), ret0 }, /* _ZN2nn2oe17EnableCrashReportEv */
  { SDK(0x323e50), ret0 }, /* _ZN2nn2oe18DisableCrashReportEv */
  { SDK(0x323eb0), ret0 }, /* _ZN2nn2oe14RestartProgramEPKvm */
  { SDK(0x323fc0), ret0 }, /* _ZN2nn2oe14ExecuteProgramEiPKvm */
  { SDK(0x324060), ret0 }, /* _ZN2nn2oe30JumpToSubProgramForDevelopmentENS_13ApplicationIdEPKvm */
  { SDK(0x3240b0), ret0 }, /* _ZN2nn2oe27SetTvPowerStateMatchingModeENS0_24TvPowerStateMatchingModeE */
  { SDK(0x324110), ret0 }, /* _ZN2nn2oe30PerformHomeButtonShortPressingEv */
  { SDK(0x324170), ret0 }, /* _ZN2nn2oe29PerformHomeButtonLongPressingEv */
  { SDK(0x3241d0), ret0 }, /* _ZN2nn2oe33PerformCaptureButtonShortPressingEv */
  { SDK(0x324230), ret0 }, /* _ZN2nn2oe32PerformCaptureButtonLongPressingEv */
  { SDK(0xbbfde0), ret0 }, /* _ZN2nn2am12g_InterfacesE */
  { SDK(0xc1e300), ret0 }, /* _ZN2nn2am22g_AppletResourceUserIdE */
};

static int ov_cmp(const void *x, const void *y) {
  uint64_t a = ((const Ov *)x)->a, b = ((const Ov *)y)->a;
  return (a > b) - (a < b);
}

uint64_t nx_app_scene; /* TEMP DEBUG: latest object passed to the app step machine */
unsigned long nx_gate_hits, nx_gate_2b0, nx_gate_2b1; /* TEMP DEBUG: first-run gate counts */
unsigned long nx_gate_in, nx_latch1, nx_latch2, nx_latch_cb; /* TEMP DEBUG: latch path markers */
uint64_t nx_gate_sm, nx_gate_scene, nx_gate_step, nx_l1a, nx_l2a; /* TEMP DEBUG: gate-time capture */
unsigned long nx_gate_n; /* TEMP DEBUG */
unsigned long nx_evt_calls, nx_sc_calls; uint64_t nx_evt_w0, nx_evt_w1; /* TEMP DEBUG: scene request */
uint64_t nx_app_lr, nx_app_obj, nx_seq_lr, nx_wrap_vt, nx_wrap_sub; /* TEMP DEBUG: driver chain */
static unsigned long nx_app_calls, nx_seq_calls;     /* TEMP DEBUG: app/sequence tick counts */
unsigned long nx_wb_state_n; /* A17: scene load-task state write-backs performed (see 0x2c4c930) */

int nx_override(Ctx *c, uint64_t a) {
  extern int nx_experiments_on;
  (void)nx_experiments_on;
  /* TEMP DEBUG: per-host-thread ring of the last dispatches into the
     title-scene consumer, dumped by nx_fault so the crashing call's entry
     registers survive any logging cap. */
  if (a >= 0x24eec00ull && a < 0x24ef0a0ull) {
    nx_ering[nx_ering_n & 15u].a = a; nx_ering[nx_ering_n & 15u].x0 = c->x[0];
    nx_ering[nx_ering_n & 15u].x1 = c->x[1]; nx_ering[nx_ering_n & 15u].x9 = c->x[9];
    nx_ering[nx_ering_n & 15u].st = (uint32_t)nx_ld32(c, 0x3c9f420ull);
    nx_ering_n++;
  }
  if (a == 0x24eec60ull) { /* TEMP DEBUG: replicate the descriptor selection at
       0x24eec80..0x24eecbc exactly:
         x8 = [x1+0x18] (index), x10 = [x0+0x30] (array base),
         w9 = [x0+0x28] (count), desc = (count > index) ? base + index*0xa0
         : base; byte[desc+0x98] bit1 selects the external element-list
       branch (count [desc+0x80], base [desc+0x88]). Watch that base. */
    extern uint64_t nx_w_narr;
    uint64_t o = c->x[0], a1 = c->x[1];
    uint64_t idx = (a1 && a1 + 0x20 <= nx_mem_size) ? nx_ld64(c, a1 + 0x18) : 0;
    uint64_t abase = (o && o + 0x34 <= nx_mem_size) ? nx_ld64(c, o + 0x30) : 0;
    uint32_t cnt = (o && o + 0x2c <= nx_mem_size) ? nx_ld32(c, o + 0x28) : 0;
    uint64_t desc = (abase && cnt > (uint32_t)idx) ? abase + idx * 0xa0ull : abase;
    uint8_t flag = (desc && desc + 0x99 <= nx_mem_size) ? nx_ld8(c, desc + 0x98) : 0;
    uint32_t st_r = (uint32_t)nx_ld32(c, 0x3c9f420ull);
    if (flag & 2) {
      uint64_t elbase = (desc + 0x90 <= nx_mem_size) ? nx_ld64(c, desc + 0x88) : 0;
      int32_t elcnt = (desc + 0x84 <= nx_mem_size) ? (int32_t)nx_ld32(c, desc + 0x80) : 0;
      { /* Compare the count the consumer will iterate with the number the
           publisher last reported for this descriptor. */
        extern int nx_pub_get(uint64_t, uint32_t *);
        uint32_t pubc = 0;
        int found = nx_pub_get(desc, &pubc);
        static unsigned cm;
        if (cm++ < 160)
          fprintf(stderr, "[cntcmp] desc=%#llx use=%d pub_found=%d pub=%u st=%u tid=%u%s\n",
                  (unsigned long long)desc, (int)elcnt, found, (unsigned)pubc,
                  (unsigned)st_r, nx_host_tid(),
                  (found && (uint32_t)elcnt > pubc) ? " MISMATCH" : "");
      }
      { static unsigned dc;
        if (dc++ < 60)
          fprintf(stderr, "[descp] desc=%#llx flag=%#x cnt=%d base=%#llx idx=%#llx n=%u st=%u tid=%u\n",
                  (unsigned long long)desc, (unsigned)flag, elcnt,
                  (unsigned long long)elbase, (unsigned long long)idx, (unsigned)cnt,
                  (unsigned)st_r, nx_host_tid()); }
      if (elbase) {
        { static uint64_t seen;
          if (seen != elbase) {
            seen = elbase;
            fprintf(stderr, "[descb] watch=%#llx count=%d st=%u tid=%u\n",
                    (unsigned long long)elbase, elcnt, (unsigned)st_r, nx_host_tid());
          } }
      }
    }
  }
  if (a == 0x24eeeb4ull) { /* TEMP DEBUG: exact badslot check at the external
       list's count/base load, before the consumer starts iterating it. */
    uint64_t d = c->x[9];
    uint32_t bad = nx_probe_bad_external_list(c, d);
    if (bad != UINT32_MAX) {
      int32_t count = (int32_t)nx_ld32(c, d + 0x80ull);
      uint64_t base = nx_ld64(c, d + 0x88ull);
      nx_watch_list_add(base, (uint32_t)count);
      fprintf(stderr, "[dactual] desc=%#llx count=%d base=%#llx bad_idx=%u bad_record=%#llx st=%u lr=%#llx tid=%u\n",
              (unsigned long long)d, count, (unsigned long long)base, bad,
              (unsigned long long)(base + (uint64_t)bad * 0x18ull),
              (unsigned)nx_ld32(c, 0x3c9f420ull),
              (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  if (a >= 0x24eec00ull && a < 0x24ef0a0ull) { /* TEMP DEBUG: which entry into
       the title-scene consumer does each thread actually dispatch to? Only
       sample the title stage (st>=12); boot-time calls filled the old cap. */
    static unsigned en;
    uint32_t st_ = (uint32_t)nx_ld32(c, 0x3c9f420ull);
    if (st_ >= 12 && en++ < 120)
      fprintf(stderr, "[entry] a=%#llx x0=%#llx x1=%#llx x9=%#llx st=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[0],
              (unsigned long long)c->x[1], (unsigned long long)c->x[9],
              (unsigned)st_, nx_host_tid());
    if (a == 0x24eeea8ull) { /* inner-list block entered directly: x9 is the
         sub-descriptor and [x9+0x88] is the element array. */
      extern uint64_t nx_w_narr;
      uint64_t s9 = c->x[9];
      uint64_t b9 = (s9 && s9 + 0x90 <= nx_mem_size) ? nx_ld64(c, s9 + 0x88) : 0;
      if (b9) {
        nx_w_narr = b9;
        { static unsigned n9;
          if (n9++ < 16)
            fprintf(stderr, "[entry9] s=%#llx base=%#llx st=%u tid=%u\n",
                    (unsigned long long)s9, (unsigned long long)b9,
                    (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid()); }
      }
    }
  }
  { /* TEMP DEBUG: bounded dispatch window after the load task's vt[+0x30]. */
    static int tr_on; static unsigned tr_n, tr_tid; static uint64_t tr_a, tr_lr;
    if (tr_on && nx_host_tid() == tr_tid && tr_n < 4096) {
      tr_n++;
      if (a != tr_a || c->x[30] != tr_lr) {
        tr_a = a; tr_lr = c->x[30];
        fprintf(stderr, "[tr] n=%u a=%#llx lr=%#llx\n", tr_n,
                (unsigned long long)a, (unsigned long long)c->x[30]);
      }
      if (tr_n >= 4096) tr_on = 0;
    }
    if (a == 0x2c4c8a0ull && !tr_on) {
      uint64_t sc0 = nx_ld64(c, 0x3c9f320ull);
      uint64_t d8o = (sc0 && sc0 + 0x8d8ull <= nx_mem_size) ? nx_ld64(c, sc0 + 0x8d0ull) : 0;
      if (d8o && c->x[0] == d8o) {
        tr_on = 1; tr_n = 0; tr_tid = nx_host_tid();
        fprintf(stderr, "[tr] arm st=%u tid=%u\n",
                (unsigned)nx_ld32(c, 0x3c9f420ull), tr_tid);
      }
    }
  }
  { /* PERF: sdk memset/memcpy/memmove run as host calls (exact ABI). The
       lifted byte loops are orders of magnitude slower and the loader copies
       tens of megabytes through them. */
    if (a == 0x44f7a70ull || a == 0x44cb770ull || a == 0x44cbb90ull) {
      uint64_t dst = c->x[0], src = c->x[1], n = c->x[2];
      if (dst && n && n < (1ull << 30) && dst + n <= nx_mem_size &&
          (a == 0x44f7a70ull || (src && src + n <= nx_mem_size))) {
        { /* TEMP DEBUG: bulk writes bypass store hooks; watch the A17 gate/status too. */
          uint64_t end_ = dst + n;
          uint32_t st_ = *(volatile uint32_t *)(nx_mem + 0x3c9f420ull);
          uint64_t sc_ = (0x3c9f328ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + 0x3c9f320ull) : 0;
          uint64_t d8_ = (sc_ && sc_ + 0x8d8ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + sc_ + 0x8d0ull) : 0;
          if (dst <= 0x3c9fd98ull && end_ > 0x3c9fd98ull) {
            static unsigned g98b;
            if (g98b++ < 120)
              fprintf(stderr, "[g98b] gate_va=0x3c9fd98 op=%#llx dst=%#llx src=%#llx n=%#llx old=%#x lr=%#llx st=%u tid=%u\n",
                      (unsigned long long)a, (unsigned long long)dst,
                      (unsigned long long)src, (unsigned long long)n,
                      (unsigned)nx_ld8(c, 0x3c9fd98ull), (unsigned long long)c->x[30], st_, nx_host_tid());
          }
          if (d8_ && d8_ + 0x44ull <= nx_mem_size && d8_ + 0x40ull >= dst && d8_ + 0x40ull < end_ && st_ >= 7) {
            static unsigned d8b;
            if (d8b++ < 120)
              fprintf(stderr, "[d8b] task=%#llx op=%#llx dst=%#llx src=%#llx n=%#llx off=%#llx old=%#x lr=%#llx st=%u tid=%u\n",
                      (unsigned long long)d8_, (unsigned long long)a,
                      (unsigned long long)dst, (unsigned long long)src,
                      (unsigned long long)n, (unsigned long long)(d8_ + 0x40ull - dst),
                      (unsigned)nx_ld32(c, d8_ + 0x40ull), (unsigned long long)c->x[30], st_, nx_host_tid());
          }
          uint64_t jb_ = (d8_ && d8_ + 0x30ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + d8_ + 0x28ull) : 0;
          uint64_t w_ = jb_ ? jb_ + 0xd4ull : 0;
          if (w_ && w_ >= dst && w_ < end_) {
            static unsigned bw;
            if (bw++ < 40)
              fprintf(stderr, "[bw] a=%#llx dst=%#llx n=%#llx off=%#llx lr=%#llx st=%u tid=%u\n",
                      (unsigned long long)a, (unsigned long long)dst, (unsigned long long)n,
                      (unsigned long long)(w_ - dst), (unsigned long long)c->x[30], st_, nx_host_tid());
          }
        }
        { /* TEMP DEBUG: does a bulk copy carry a bit0-tagged pointer into or out
             of the model heap? Scan the source (budgeted; large loader copies
             included) for the 0x…101 form. */
          static unsigned bc;
          uint64_t dhi = dst + n;
          int dheap = dhi > 0xb5a37830ull && dst < 0xcaa37830ull;
          int sheap = a != 0x44f7a70ull && src + n > 0xb5a37830ull && src < 0xcaa37830ull;
          int dapp = dhi > 0x0a000000ull && dst < 0xcd500000ull;
          int sapp = a != 0x44f7a70ull && src + n > 0x0a000000ull && src < 0xcd500000ull;
          int dstack = dhi > 0x06000000ull && dst < 0x10000000ull;
          int sstack = a != 0x44f7a70ull && src + n > 0x06000000ull && src < 0x10000000ull;
          if (bc < 80 && a != 0x44f7a70ull && (dheap || sheap || dapp || sapp || dstack || sstack)) {
            bc++;
            if (sheap || sapp || sstack) nx_scan_tagged(c, src, n, "ovl-src");
          }
        }
        if (n <= 4096) {
          /* A17: does this bulk copy move any scene-start chain pointer?  The
             closures are built through these fast paths, bypassing the store
             hook. */
          static const uint64_t want[14] = {
            0x1e2c4f8ull, 0x1e2c544ull, 0x1e2c570ull,
            0x1e2ef3cull, 0x1e2ef48ull, 0x1e2ef50ull,
            0x1e33e18ull, 0x1e33e20ull, 0x1e33e28ull,
            0x1e4ca30ull, 0x1e4ca80ull,
            0x1e4ca98ull, 0x1e4caa0ull, 0x1e4cab4ull,
          };
          static unsigned cpn;
          uint64_t bases[2] = { dst, (a != 0x44f7a70ull) ? src : 0 };
          for (int wb = 0; wb < 2; wb++) {
            uint64_t b = bases[wb];
            if (!b || b + n > nx_mem_size) continue;
            for (uint64_t off = 0; off + 8 <= n; off += 8) {
              uint64_t v = *(volatile uint64_t *)(nx_mem + b + off);
              int hit = 0;
              for (int k = 0; k < 14; k++) if (v == want[k]) { hit = 1; break; }
              if (!hit) continue;
              if (cpn++ < 24)
                fprintf(stderr, "[cp] %s=%#llx off=%#llx v=%#llx lr=%#llx st=%u tid=%u\n",
                        wb ? "src" : "dst", (unsigned long long)b,
                        (unsigned long long)off, (unsigned long long)v,
                        (unsigned long long)c->x[30],
                        (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
              break;
            }
          }
        }
        uint8_t *d = nx_mem + nx_g2p(dst, (size_t)n, c->pc);
        if (a == 0x44f7a70ull) {
          memset(d, (int)(uint8_t)src, (size_t)n);
        } else {
          uint8_t *s = nx_mem + nx_g2p(src, (size_t)n, c->pc);
          memmove(d, s, (size_t)n);
        }
        { uint64_t dhi = dst + n;
          int dmodel = dhi > 0xb5a37830ull && dst < 0xcaa37830ull;
          int dapp2 = dhi > 0x0a000000ull && dst < 0xcd500000ull;
          int dstack2 = dhi > 0x06000000ull && dst < 0x10000000ull;
          if (a != 0x44f7a70ull && (dmodel || dapp2 || dstack2))
            nx_scan_tagged(c, dst, n, "ovl-dst-after");
        }
        /* Completed bulk writes bypass the lifted store helpers. */
        if (nx_write_trace_enabled)
          nx_write_trace_span(c, dst, (uint64_t)(d - nx_mem), (size_t)n, 2);
        c->x[0] = dst;
        { static unsigned mc;
          if (mc++ < 8)
            fprintf(stderr, "[mem] %s dst=%#llx src/val=%#llx n=%#llx\n",
                    a == 0x44f7a70ull ? "memset" : (a == 0x44cb770ull ? "memcpy" : "memmove"),
                    (unsigned long long)dst, (unsigned long long)src,
                    (unsigned long long)n); }
        return 1;
      }
    }
  }
  { /* TEMP DEBUG: every dispatch whose x0 is the loader worker thread object. */
    extern uint64_t nx_w_fun; extern int nx_w_funn;
    if (nx_w_fun && c->x[0] == nx_w_fun && nx_w_funn < 80) {
      nx_w_funn++;
      fprintf(stderr, "[wcall] a=%#llx lr=%#llx x1=%#llx x2=%#llx tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[30],
              (unsigned long long)c->x[1], (unsigned long long)c->x[2], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: the request-list poll dispatch inside 0x29305b0. */
    if (c->x[30] == 0x2930680ull) {
      static unsigned pp;
      if (pp++ < 60)
        fprintf(stderr, "[poll] a=%#llx x0=%#llx x1=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: dispatches whose x0 is the request Job of the loading node. */
    extern uint64_t nx_w_req; extern int nx_w_reqn;
    if (nx_w_req && c->x[0] == nx_w_req && nx_w_reqn < 80) {
      nx_w_reqn++;
      fprintf(stderr, "[rcall] a=%#llx lr=%#llx x1=%#llx x2=%#llx tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[30],
              (unsigned long long)c->x[1], (unsigned long long)c->x[2], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: who calls the task-list helper 0x2a55900 and with what task. */
    if (a == 0x2a55900ull) {
      static unsigned t40; static uint64_t seen[16]; static unsigned ns;
      uint64_t t = c->x[1];
      int isnew = 1;
      for (unsigned i = 0; i < ns; i++) if (seen[i] == t) { isnew = 0; break; }
      if (t == 0xb3ee53f0ull) {
        if (t40++ < 20)
          fprintf(stderr, "[t40] D8 f40=%#x lr=%#llx st=%u tid=%u\n",
                  (unsigned)(t + 0x44 <= nx_mem_size ? nx_ld32(c, t + 0x40ull) : 0xdeadbeefu),
                  (unsigned long long)c->x[30],
                  (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      } else if (isnew && ns < 16 && nx_ld32(c, 0x3c9f420ull) >= 3) {
        seen[ns++] = t;
        { uint64_t o = c->x[0];
          fprintf(stderr, "[t40] new t=%#llx f40=%#x owner=%#llx c24=%d c28=%d arr30=%#llx lr=%#llx st=%u tid=%u\n",
                  (unsigned long long)t,
                  (unsigned)(t && t + 0x44 <= nx_mem_size ? nx_ld32(c, t + 0x40ull) : 0xdeadbeefu),
                  (unsigned long long)o,
                  (int)(o && o + 0x30 <= nx_mem_size ? nx_ld32(c, o + 0x24ull) : -1),
                  (int)(o && o + 0x30 <= nx_mem_size ? nx_ld32(c, o + 0x28ull) : -1),
                  (unsigned long long)(o && o + 0x38 <= nx_mem_size ? nx_ld64(c, o + 0x30ull) : 0ull),
                  (unsigned long long)c->x[30],
                  (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
        }
      }
    }
  }
  { /* TEMP DEBUG: who calls the job start routine 0x226cec0. */
    if (a == 0x226cec0ull) {
      static unsigned st_;
      uint64_t j = c->x[0];
      uint64_t jvt = (j && j + 8 <= nx_mem_size) ? nx_ld64(c, j) : 0;
      uint32_t stg = *(volatile uint32_t *)(nx_mem + 0x3c9f420ull);
      if ((stg >= 3 || jvt == 0x3c0ede8ull) && st_++ < 40)
        fprintf(stderr, "[stt] job=%#llx vt=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)j,
                (unsigned long long)(j && j + 8 <= nx_mem_size ? nx_ld64(c, j) : 0ull),
                (unsigned long long)c->x[30],
                (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: job lifecycle entry points (TryStart / Execute). */
    if (a == 0x226dbb0ull || a == 0x226db10ull) {
      static unsigned jl;
      uint64_t j = c->x[0];
      if (j == 0xb3ea4b90ull && a == 0x226dbb0ull)
        fprintf(stderr, "[jl] TryStart c8=%#llx d4=%#x d8=%#x x1=%#llx st=%u tid=%u\n",
                (unsigned long long)nx_ld64(c, j + 0xc8ull),
                (unsigned)(nx_ld32(c, j + 0xd4ull)), (unsigned)(nx_ld32(c, j + 0xd8ull)),
                (unsigned long long)c->x[1],
                (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
      if (j == 0xb3ea4b90ull && jl++ < 40)
        fprintf(stderr, "[jl] a=%#llx job=%#llx vt=%#llx x1=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)j,
                (unsigned long long)(j && j + 8 <= nx_mem_size ? nx_ld64(c, j) : 0ull),
                (unsigned long long)c->x[1],
                (unsigned)(*(volatile uint32_t *)(nx_mem + 0x3c9f420ull)), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: app-class init slots 0x1e12160 (+0x4e0) and 0x1e121d0 (+0x4f0). */
    if (a == 0x1e12160ull || a == 0x1e121d0ull) {
      static unsigned sl;
      if (sl++ < 30)
        fprintf(stderr, "[slot] a=%#llx obj=%#llx vt=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)(c->x[0] && c->x[0] + 8 <= nx_mem_size ? nx_ld64(c, c->x[0]) : 0ull),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: is the scene-helper constructor 0x1e10550 ever called? */
    static const uint64_t ctfs[4] = {0x1e10550ull, 0x1e2d8a0ull, 0x1e2d920ull, 0x1e2f9a0ull};
    for (int ci = 0; ci < 4; ci++) if (a == ctfs[ci]) {
      static unsigned ctf;
      if (ctf++ < 40)
        fprintf(stderr, "[ctf] a=%#llx x0=%#llx x1=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: any dispatch mentioning the scene load task Job in x0/x1. */
    static uint64_t dja;
    if (!dja && 0x3c9f328ull <= nx_mem_size) {
      uint64_t sc = nx_ld64(c, 0x3c9f320ull);
      uint64_t d8 = (sc && sc + 0x8d8ull <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0ull) : 0;
      if (d8 && d8 + 0x30 <= nx_mem_size) dja = nx_ld64(c, d8 + 0x28ull);
    }
    if (dja && (c->x[0] == dja || c->x[1] == dja)) {
      static unsigned djn;
      if (djn++ < 60) {
        uint64_t t = c->x[1], w0 = 0, w1 = 0, tv = 0;
        if (t && t + 0x10 <= nx_mem_size) { w0 = nx_ld64(c, t); w1 = nx_ld64(c, t + 8); }
        if (w0 >= 0x1000000ull && w0 < 0x3d66000ull && w0 + 8 <= nx_mem_size) tv = nx_ld64(c, w0);
        fprintf(stderr, "[d8a] a=%#llx x0=%#llx x1=%#llx x1w0=%#llx x1w1=%#llx x1vt=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)w0, (unsigned long long)w1,
                (unsigned long long)tv, (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      }
    }
  }
  { /* TEMP DEBUG: candidate writers of [0x3cc4a40]+0xd0 (tile progress). */
    static const uint64_t tw[6] = {0x1df6338ull,0x1df7004ull,0x1df9734ull,0x1df9cf4ull,0x1e0d2f8ull,0x1e0efb4ull};
    for (int ti = 0; ti < 6; ti++) if (a == tw[ti]) {
      static unsigned twn;
      if (twn++ < 30)
        fprintf(stderr, "[tw] a=%#llx x22=%#llx x26=%#llx x23=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[22], (unsigned long long)c->x[26],
                (unsigned long long)c->x[23], (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: scene handler 0x1e12210 entry state. */
    if (a == 0x1e12210ull) {
      static unsigned sc;
      if (sc++ < 24)
        fprintf(stderr, "[sc2] x0=%#llx x1=%#llx x2=%#llx f8=%#llx f10=%#llx f40=%#x lr=%#llx st=%u tid=%u\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2],
                (unsigned long long)(c->x[0] && c->x[0] + 0x18 <= nx_mem_size ? nx_ld64(c, c->x[0] + 8) : 0ull),
                (unsigned long long)(c->x[0] && c->x[0] + 0x18 <= nx_mem_size ? nx_ld64(c, c->x[0] + 0x10) : 0ull),
                (unsigned)(c->x[0] && c->x[0] + 0x44 <= nx_mem_size ? nx_ld32(c, c->x[0] + 0x40) : 0xdeadbeefu),
                (unsigned long long)c->x[30], (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: completion thunk steps 0x1e479e0 and 0x1e121d0. */
    if (a == 0x1e479e0ull || a == 0x1e121d0ull) {
      static unsigned cc;
      uint64_t o = c->x[0];
      uint64_t f = (a == 0x1e479e0ull && o && o + 0x60 <= nx_mem_size) ? nx_ld64(c, o + 0x58ull) : 0;
      uint64_t fv = (f && f + 8 <= nx_mem_size) ? nx_ld64(c, f) : 0;
      if (cc++ < 40)
        fprintf(stderr, "[cc] a=%#llx o=%#llx f=%#llx fvt=%#llx fvt10=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)o, (unsigned long long)f,
                (unsigned long long)fv,
                (unsigned long long)(fv && fv + 0x18 <= nx_mem_size ? nx_ld64(c, fv + 0x10) : 0ull),
                (unsigned long long)c->x[30], (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: scene step 0x1e0bf90 re-entry vs task setup. */
    static unsigned ds_in, ds_n, ds_s;
    if (a == 0x1e0bf90ull) {
      ds_in++;
      if (ds_n++ < 20)
        fprintf(stderr, "[ds] step x0=%#llx in=%u st=%u tid=%u\n",
                (unsigned long long)c->x[0], ds_in,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    } else if (a == 0x2c4c930ull && ds_in && ds_s++ < 20) {
      fprintf(stderr, "[ds] setup-inside x0=%#llx in=%u st=%u tid=%u\n",
              (unsigned long long)c->x[0], ds_in,
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: entry of the 0x29ec620 math/RNG routine (tid=35 loop). */
    if (a == 0x29ec620ull) {
      static unsigned rng;
      if (rng++ < 20)
        fprintf(stderr, "[rng] lr=%#llx x0=%#llx x1=%#llx x2=%#llx x3=%#llx st=%u tid=%u\n",
                (unsigned long long)c->x[30], (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned long long)c->x[3],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: job-lifecycle calls on the scene load task's Job. */
    uint64_t sc0 = nx_ld64(c, 0x3c9f320ull);
    uint64_t d8o = (sc0 && sc0 + 0x8d8ull <= nx_mem_size) ? nx_ld64(c, sc0 + 0x8d0ull) : 0;
    uint64_t job = (d8o && d8o + 0x30 <= nx_mem_size) ? nx_ld64(c, d8o + 0x28ull) : 0;
    if (job && (a == 0x226dbb0ull || a == 0x226db10ull || a == 0x226d1e0ull ||
                a == 0x226e040ull || a == 0x226dfa0ull) && c->x[0] == job) {
      static unsigned dj;
      if (dj++ < 80)
        fprintf(stderr, "[d8j] a=%#llx job=%#llx x1=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)job,
                (unsigned long long)c->x[1], (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: every dispatch whose x0 is the scene load task (d800). */
    uint64_t sc0 = nx_ld64(c, 0x3c9f320ull);
    uint64_t d8o = (sc0 && sc0 + 0x8d8ull <= nx_mem_size) ? nx_ld64(c, sc0 + 0x8d0ull) : 0;
    if (d8o && c->x[0] == d8o) {
      static unsigned d8c;
      if (d8c++ < 120)
        fprintf(stderr, "[d8c] a=%#llx lr=%#llx x1=%#llx f10=%#llx f18=%#llx f40=%#x st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[30],
                (unsigned long long)c->x[1],
                (unsigned long long)nx_ld64(c, d8o + 0x10ull),
                (unsigned long long)nx_ld64(c, d8o + 0x18ull),
                (unsigned)nx_ld32(c, d8o + 0x40ull),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  { /* TEMP DEBUG: loader-manager notify callers. */
    if (a == 0x2c95150ull || a == 0x2c94f80ull) {
      static unsigned mg;
      if (mg++ < 60)
        fprintf(stderr, "[mgr] a=%#llx x0=%#llx x1=%#llx x2=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: flow state-9 readiness poll (0x1e3a428..0x1e3a4c0).
       The flow waits for every registry entry of type 0x3ca3890 whose
       vt[+0x28] (0x25d3510 = byte[+0x17c]&1) reports ready.  Log the
       matcher/ready calls the flow makes and the first execution of the
       request-node step (0x25d3520) so we can tell "never polled" from
       "polled and never ready". */
    if (a == 0x25d3310ull && c->x[30] == 0x1e3a480ull) {
      static unsigned f9m;
      if (f9m++ < 24)
        fprintf(stderr, "[fl9] match x0=%#llx x1=%#llx tid=%u\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1], nx_host_tid());
    }
    if (a == 0x25d3510ull && c->x[30] == 0x1e3a4c0ull) {
      static unsigned f9r;
      uint64_t j = c->x[0];
      unsigned b = (j && j + 0x17d <= nx_mem_size) ? nx_ld32(c, j + 0x17c) : 0xdeadbeefu;
      if (f9r++ < 24 || (f9r & 1023) == 0)
        fprintf(stderr, "[fl9] ready job=%#llx f17c=%#x st=%u tid=%u\n",
                (unsigned long long)j, b,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x25d3520ull) {
      static unsigned rq;
      if ((rq++ & 63) == 0)
        fprintf(stderr, "[rq2] exec x0=%#llx lr=%#llx n=%u tid=%u\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[30], rq, nx_host_tid());
    }
    if (a == 0x1e07b90ull) {
      /* One-shot: the flow dispatcher indexes a relative jump table at
         0x36112c4 by the flow state.  Dump every target so the state-0
         handler (the long st=0 stall after the load) can be analysed. */
      static unsigned jto;
      if (!jto) {
        jto = 1;
        uint64_t base = 0x36112c4ull;
        fprintf(stderr, "[jto] flow state=%u base=%#llx\n",
                (unsigned)nx_ld32(c, 0x3c9f420ull), (unsigned long long)base);
        for (uint32_t s = 0; s <= 12 && base + s * 4 + 4 <= nx_mem_size; s++) {
          int32_t off = (int32_t)nx_ld32(c, base + s * 4);
          fprintf(stderr, "[jto]  st=%u off=%d target=%#llx\n", s, off,
                  (unsigned long long)(base + (int64_t)off));
        }
        /* The sequence class vtable is a static object filled by relocations;
           dump its slots and the global the st=12 handler consults. */
        uint64_t vt = 0x3b6c078ull;
        fprintf(stderr, "[vt] vt=%#llx g2856=%#llx:",
                (unsigned long long)vt,
                (unsigned long long)nx_ld64(c, 0x3cc4000ull + 2856ull));
        for (int i = 0; i < 16 && vt + (uint64_t)(i + 1) * 8 <= nx_mem_size; i++)
          fprintf(stderr, " %#llx", (unsigned long long)nx_ld64(c, vt + (uint64_t)i * 8));
        fputc('\n', stderr);
        { /* Which vtables/tables reference the scene -> request-consumer chain?
             Wider data range: the tiny wrapper entrants may live outside the
             main vtable window. */
          uint64_t want[14] = { 0x1e2c4f8ull, 0x1e2c544ull, 0x1e2c570ull,
                                0x1e2ef3cull, 0x1e2ef48ull, 0x1e2ef50ull,
                                0x1e33e18ull, 0x1e33e20ull, 0x1e33e28ull,
                                0x1e4ca30ull, 0x1e4ca80ull,
                                0x1e4ca98ull, 0x1e4caa0ull, 0x1e4cab4ull };
          unsigned found = 0;
          for (uint64_t a2 = 0x1000000ull; a2 + 8 <= 0x3e10000ull && a2 + 8 <= nx_mem_size; a2 += 8) {
            uint64_t v = *(volatile uint64_t *)(nx_mem + a2);
            int hit = 0;
            for (int k = 0; k < 14; k++) if (v == want[k]) { hit = 1; break; }
            if (!hit) continue;
            if (found++ < 12)
              fprintf(stderr, "[vtx] slot=%#llx val=%#llx n1=%#llx n2=%#llx\n",
                      (unsigned long long)a2, (unsigned long long)v,
                      (unsigned long long)(a2 >= 8 ? nx_ld64(c, a2 - 8) : 0ull),
                      (unsigned long long)(a2 + 16 <= nx_mem_size ? nx_ld64(c, a2 + 8) : 0ull));
          }
          fprintf(stderr, "[vtx] found=%u\n", found);
        }
      }
    }
    if (a == 0x1e08148ull) {
      /* st=12 handler: drives the installed sequence object [scene+0x2a8]
         through vt[+0x20].  Record the step function so its internal state
         machine can be inspected. */
      static unsigned sqn;
      uint64_t sc = nx_ld64(c, 0x3c9f320ull);
      uint64_t sq = (sc && sc + 0x2b0ull <= nx_mem_size) ? nx_ld64(c, sc + 0x2a8ull) : 0;
      uint64_t vt = (sq && sq + 8 <= nx_mem_size) ? nx_ld64(c, sq) : 0;
      uint64_t fn = (vt && vt + 0x28 <= nx_mem_size) ? nx_ld64(c, vt + 0x20ull) : 0;
      uint32_t s8 = (sc && sc + 0x8caull <= nx_mem_size) ? nx_ld32(c, sc + 0x8c9ull) : 0;
      if (sqn++ < 12)
        fprintf(stderr, "[sq] seq=%#llx vt=%#llx step=%#llx s8c9=%u tid=%u\n",
                (unsigned long long)sq, (unsigned long long)vt,
                (unsigned long long)fn, s8, nx_host_tid());
    }
    { /* Demo102_0 request consumers: per-function budget, so one polling
         loop cannot hide the others. */
      static unsigned csm[6];
      int idx = -1;
      switch (a) {
        case 0x1defe80ull: idx = 0; break;
        case 0x1df07bcull: idx = 1; break;
        case 0x1e0096cull: idx = 2; break;
        case 0x1e00b70ull: idx = 3; break;
        case 0x1e105dcull: idx = 4; break;
        case 0x1e1d0bcull: idx = 5; break;
        default: break;
      }
      if (idx >= 0 && csm[idx]++ < 4)
        fprintf(stderr, "[csm] i=%d a=%#llx lr=%#llx st=%u tid=%u\n", idx,
                (unsigned long long)a, (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1e1d0dcull) {
      /* Flow's persistent request poller: this is the virtual call through
         [[scene+0x1d0]]+vtable[+0x18].  Resolve/log its target and request
         string to discover why the Demo102_0 request is not starting a scene. */
      static unsigned polln;
      uint64_t sc = c->x[28];
      uint64_t obj = (sc && sc + 0x1d8ull <= nx_mem_size) ? nx_ld64(c, sc + 0x1d0ull) : 0;
      uint64_t vt = (obj && obj + 8 <= nx_mem_size) ? nx_ld64(c, obj) : 0;
      uint64_t fn = (vt && vt + 0x20 <= nx_mem_size) ? nx_ld64(c, vt + 0x18ull) : 0;
      uint64_t rp = nx_ld64(c, 0x3c9ed98ull);
      if (polln++ < 24 || (polln & 4095u) == 0)
        fprintf(stderr, "[rqp] n=%u obj=%#llx vt=%#llx fn=%#llx req=%#llx name=%02x%02x%02x%02x state=%u tid=%u\n",
                polln, (unsigned long long)obj, (unsigned long long)vt,
                (unsigned long long)fn, (unsigned long long)rp,
                (unsigned)nx_ld8(c, rp), (unsigned)nx_ld8(c, rp + 1),
                (unsigned)nx_ld8(c, rp + 2), (unsigned)nx_ld8(c, rp + 3),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1e00c48ull || a == 0x1e00c64ull || a == 0x1e00c6cull || a == 0x1e00c78ull) {
      /* Flow post-request branch: log the scene object's method target/result,
         +0x3a8 flag and final x20 branch selector. */
      static unsigned cbn;
      uint64_t o = c->x[19];
      extern uint64_t nx_w_smobj;
      if (a == 0x1e00c48ull && o) nx_w_smobj = o;
      uint64_t vt = (o && o + 8 <= nx_mem_size) ? nx_ld64(c, o) : 0;
      uint64_t fn = (vt && vt + 0x18 <= nx_mem_size) ? nx_ld64(c, vt + 0x10ull) : 0;
      if (cbn++ < 20)
        fprintf(stderr, "[cbr] a=%#llx o=%#llx vt=%#llx fn10=%#llx x0=%#llx x8=%#llx x20=%#llx f3a8=%u st=%u\n",
                (unsigned long long)a, (unsigned long long)o, (unsigned long long)vt,
                (unsigned long long)fn, (unsigned long long)c->x[0],
                (unsigned long long)c->x[8], (unsigned long long)c->x[20],
                (unsigned)(o && o + 0x3a9ull <= nx_mem_size ? nx_ld8(c, o + 0x3a8ull) : 0xffu),
                (unsigned)nx_ld32(c, 0x3c9f420ull));
    }
    if (a == 0x1e00c64ull || a == 0x1e00c68ull || a == 0x1e00c78ull) {
      static unsigned cg;
      if (cg++ < 24) {
        uint64_t o = c->x[19];
        fprintf(stderr, "[cbr2] a=%#llx x0=%#llx x8=%#llx x20=%#llx obj=%#llx f3a8=%u st=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[8], (unsigned long long)c->x[20],
                (unsigned long long)o,
                (unsigned)(o && o + 0x3a9ull <= nx_mem_size ? nx_ld8(c, o + 0x3a8ull) : 0xffu),
                (unsigned)nx_ld32(c, 0x3c9f420ull));
      }
    }
    if (a == 0x2a2ab80ull) {
      static unsigned rg;
      if (rg++ < 24) {
        fprintf(stderr, "[ready] obj=%#llx arg=%#llx gates=",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1]);
        for (uint64_t off=0xa0; off<=0xd8; off+=8)
          fprintf(stderr,"%u,",(unsigned)nx_ld8(c,0x3c8b000ull+off));
        fprintf(stderr," st=%u tid=%u\n", (unsigned)nx_ld32(c,0x3c9f420ull), nx_host_tid());
      }
    }
    if (a == 0x3127fc0ull) {
      uint64_t addr = c->x[0];
      if (addr >= 0x3c8b0a0ull && addr <= 0x3c8b0d8ull) {
        static unsigned wg;
        if (wg++ < 40)
          fprintf(stderr, "[wg] target=%#llx x0=%#llx x1=%#llx x2=%#llx lr=%#llx flag=%u tid=%u st=%u\n",
                  (unsigned long long)nx_ld64(c, 0x3c7ec28ull),
                  (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                  (unsigned long long)c->x[2], (unsigned long long)c->x[30],
                  (unsigned)nx_ld8(c, addr), nx_host_tid(), (unsigned)nx_ld32(c, 0x3c9f420ull));
      }
    }
    if (a == 0x1e1d0f0ull) {
      /* The poller's second delegate is [scene+0x1e0]->vt[+0x20]; dump its
         runtime target and request-manager fields. */
      static unsigned pdn;
      uint64_t sc = c->x[28];
      uint64_t obj = (sc && sc + 0x1e8ull <= nx_mem_size) ? nx_ld64(c, sc + 0x1e0ull) : 0;
      uint64_t vt = (obj && obj + 8 <= nx_mem_size) ? nx_ld64(c, obj) : 0;
      uint64_t fn = (vt && vt + 0x28 <= nx_mem_size) ? nx_ld64(c, vt + 0x20ull) : 0;
      if (pdn++ < 16)
        fprintf(stderr, "[pd] obj=%#llx vt=%#llx fn=%#llx req=%#llx f348=%u st=%u tid=%u\n",
                (unsigned long long)obj, (unsigned long long)vt, (unsigned long long)fn,
                (unsigned long long)nx_ld64(c, 0x3c9ed98ull),
                (unsigned)nx_ld8(c, 0x3c9f348ull),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1def2f0ull) {
      static unsigned pfn;
      if (pfn++ < 16)
        fprintf(stderr, "[pfn] x0=%#llx vt=%#llx lr=%#llx req=%#llx f348=%u st=%u tid=%u\n",
                (unsigned long long)c->x[0],
                (unsigned long long)nx_ld64(c, c->x[0]),
                (unsigned long long)c->x[30],
                (unsigned long long)nx_ld64(c, 0x3c9ed98ull),
                (unsigned)nx_ld8(c, 0x3c9f348ull),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1e00b70ull || a == 0x1e00c48ull || a == 0x1e00c78ull) {
      /* Snapshot the post-request scene branch: is the scene object absent,
         and which sub-state chooses the scene-switch path? */
      static unsigned cmn;
      uint64_t req = nx_ld64(c, 0x3c9ed98ull);
      if (cmn++ < 18)
        fprintf(stderr, "[cm2] a=%#llx x8=%#llx x19=%#llx x20=%#llx x21=%#llx x22=%#llx x24=%#llx f480=%#x req=%#llx name=%02x%02x%02x%02x st=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[8],
                (unsigned long long)c->x[19], (unsigned long long)c->x[20],
                (unsigned long long)c->x[21], (unsigned long long)c->x[22],
                (unsigned long long)c->x[24], (unsigned)nx_ld32(c, 0x3c9f480ull),
                (unsigned long long)req, (unsigned)nx_ld8(c, req),
                (unsigned)nx_ld8(c, req + 1), (unsigned)nx_ld8(c, req + 2),
                (unsigned)nx_ld8(c, req + 3), (unsigned)nx_ld32(c, 0x3c9f420ull));
    }
    if (a == 0x1e4cab4ull || a == 0x1e4ca98ull || a == 0x1e4caa0ull) {
      /* Scene/demo request consumer (reads the persistent [0x3be6330] name
         pointer) and its two vtable wrappers. */
      static unsigned sc2;
      uint64_t req = (0x3be6338ull <= nx_mem_size) ? nx_ld64(c, 0x3be6330ull) : 0;
      if (sc2++ < 24 || (sc2 & 511) == 0)
        fprintf(stderr, "[sc2] a=%#llx n=%u lr=%#llx x8=%#llx req=%#llx f348=%u st=%u tid=%u\n",
                (unsigned long long)a, sc2, (unsigned long long)c->x[30],
                (unsigned long long)c->x[8], (unsigned long long)req,
                (unsigned)(0x3c9f349ull <= nx_mem_size ? *(uint8_t *)(nx_mem + 0x3c9f348ull) : 0xffu),
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1e2c570ull || a == 0x1e2ef50ull || a == 0x1e33e28ull ||
        a == 0x1e4ca30ull || a == 0x1e4ca80ull || a == 0x1e4cab4ull) {
      /* Scene -> request-consumer chain: the three scene functions call
         0x1e4ca30 -> 0x1e4ca80 -> wrappers -> 0x1e4cab4 (Demo102_0 start). */
      static unsigned chn;
      uint64_t req = (0x3be6338ull <= nx_mem_size) ? nx_ld64(c, 0x3be6330ull) : 0;
      if (chn++ < 30)
        fprintf(stderr, "[chn] a=%#llx n=%u lr=%#llx req=%#llx st=%u tid=%u\n",
                (unsigned long long)a, chn, (unsigned long long)c->x[30],
                (unsigned long long)req,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x3127fc0ull) {
      uint64_t addr = c->x[0];
      if (addr >= 0x3c8b0a0ull && addr <= 0x3c8b0d8ull) {
        static unsigned wg;
        if (wg++ < 40)
          fprintf(stderr, "[wg] target=%#llx x0=%#llx x1=%#llx x2=%#llx lr=%#llx flag=%u tid=%u st=%u\n",
                  (unsigned long long)nx_ld64(c, 0x3c7ec28ull),
                  (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                  (unsigned long long)c->x[2], (unsigned long long)c->x[30],
                  (unsigned)nx_ld8(c, addr), nx_host_tid(), (unsigned)nx_ld32(c, 0x3c9f420ull));
      }
    }
    if (a == 0x1e00c64ull || a == 0x1e00c6cull || a == 0x1e00c78ull) {
      static unsigned crn;
      if (crn++ < 24)
        fprintf(stderr, "[cr] a=%#llx x0=%#llx x8=%#llx x19=%#llx x20=%#llx x21=%#llx st=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[8], (unsigned long long)c->x[19],
                (unsigned long long)c->x[20], (unsigned long long)c->x[21],
                (unsigned)nx_ld32(c, 0x3c9f420ull));
    }
    if (a == 0x1def180ull || a == 0x1dff0dcull) {
      /* Sequence wrapper (0x1def180, calls the tick/app step) and flow tick
         (0x1dff0dc, calls the flow dispatcher) entries: driver identity and
         how the counts evolve. */
      static unsigned pn1, pn2;
      unsigned *p = (a == 0x1def180ull) ? &pn1 : &pn2;
      if ((*p)++ < 12 || ((*p) & 255) == 0)
        fprintf(stderr, "[pl] a=%#llx n=%u lr=%#llx x0=%#llx st=%u f328=%#x f330=%#x tid=%u\n",
                (unsigned long long)a, *p, (unsigned long long)c->x[30],
                (unsigned long long)c->x[0],
                (unsigned)nx_ld32(c, 0x3c9f420ull),
                (unsigned)nx_ld32(c, 0x3c9f328ull), (unsigned)nx_ld32(c, 0x3c9f330ull),
                nx_host_tid());
    }
    if (a == 0x1df2bb0ull) {
      /* Sequence tick: log every call with the app-object flags the -99 send
         depends on ([obj+808] must be 0), so the stop is directly visible. */
      static unsigned tkn;
      uint64_t o = c->x[0];
      uint32_t f808 = (o && o + 0x32cull <= nx_mem_size) ? nx_ld32(c, o + 0x328ull) : 0xdeadbeefu;
      uint32_t f812 = (o && o + 0x330ull <= nx_mem_size) ? nx_ld32(c, o + 0x32cull) : 0xdeadbeefu;
      if (tkn++ < 128)
        fprintf(stderr, "[tk] n=%u lr=%#llx x0=%#llx x1=%#llx f808=%#x f812=%#x st=%u tid=%u\n",
                tkn, (unsigned long long)c->x[30], (unsigned long long)o,
                (unsigned long long)c->x[1], f808, f812,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1df2f00ull) {
      /* App step: who calls it and with what state. */
      static unsigned apn;
      if (apn++ < 24)
        fprintf(stderr, "[ap2] n=%u lr=%#llx x0=%#llx x1=%#llx x2=%#llx st=%u tid=%u\n",
                apn, (unsigned long long)c->x[30], (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x1e1d0bcull || a == 0x1e1d0dcull) {
      /* Exact request poll: 0x1e1d0bc reads [0x3c9e000+0xd98] then branches
         here when the first name byte is nonzero.  Log the name bytes and
         the manager pointer that is passed to the virtual call. */
      static unsigned rpn;
      uint64_t rp = nx_ld64(c, 0x3c9ed98ull);
      if (rpn++ < 32)
        fprintf(stderr, "[rp] a=%#llx req=%#llx bytes=%02x%02x%02x%02x x28=%#llx x0=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)rp,
                (unsigned)nx_ld8(c, rp), (unsigned)nx_ld8(c, rp + 1),
                (unsigned)nx_ld8(c, rp + 2), (unsigned)nx_ld8(c, rp + 3),
                (unsigned long long)c->x[28], (unsigned long long)c->x[0],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x3128060ull) {
      /* Dynamic service thunk used by the st=12 Demo102_0 consumer to
         interpret a request parameter.  Resolve its current import target. */
      static unsigned t60;
      uint64_t fp = (0x3c7ec80ull <= nx_mem_size) ? nx_ld64(c, 0x3c7ec78ull) : 0;
      if (t60++ < 12)
        fprintf(stderr, "[t60] target=%#llx x0=%#llx x1=%#llx x2=%#llx x3=%#llx st=%u tid=%u\n",
                (unsigned long long)fp, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned long long)c->x[3], (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x3128070ull || a == 0x3128080ull) {
      static unsigned t70;
      uint64_t fp = (0x3c7ec90ull <= nx_mem_size) ? nx_ld64(c, 0x3c7ec80ull) : 0;
      if (t70++ < 8)
        fprintf(stderr, "[t70] a=%#llx target=%#llx x0=%#llx x1=%#llx x2=%#llx st=%u\n",
                (unsigned long long)a, (unsigned long long)fp,
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned)nx_ld32(c, 0x3c9f420ull));
    }
    if (a == 0x2a34170ull) {
      static unsigned sw3;
      if (sw3++ < 16)
        fprintf(stderr, "[s3w] obj=%#llx old=%#x new=%#x lr=%#llx st=%u tid=%u\n",
                (unsigned long long)c->x[0],
                (unsigned)(c->x[0] + 0x3acull <= nx_mem_size ? nx_ld32(c, c->x[0] + 0x3a8ull) : 0xffffffffu),
                (unsigned)(uint32_t)c->x[8], (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x2a2ab80ull) {
      /* Demo102_0 request's scene-readiness predicate.  It checks the five
         LightEvent bytes at 0x3c8b0a0..0xd0; dump them and the object once to
         see which gate keeps the scene from starting. */
      static unsigned scmn;
      if (scmn++ < 8) {
        uint64_t so = c->x[0], sv = (so && so + 8 <= nx_mem_size) ? nx_ld64(c, so) : 0;
        fprintf(stderr, "[scm] this=%#llx vt=%#llx x1=%#llx st=%u flags=",
                (unsigned long long)so, (unsigned long long)sv,
                (unsigned long long)c->x[1], (unsigned)nx_ld32(c, 0x3c9f420ull));
        for (uint64_t o = 0xa0; o <= 0xd8; o += 8)
          fprintf(stderr, " %02x:%u", (unsigned)o,
                  (unsigned)nx_ld8(c, 0x3c8b000ull + o));
        fprintf(stderr, " fields:");
        for (uint64_t o = 0; o < 0x110; o += 8)
          fprintf(stderr, " %llx", (unsigned long long)nx_ld64(c, so + o));
        fputc('\n', stderr);
        if (scmn == 1 && sv && sv + 0x200 <= nx_mem_size) {
          fprintf(stderr, "[scvt] vt=%#llx", (unsigned long long)sv);
          for (unsigned i = 0; i < 48; i++)
            fprintf(stderr, " +%02x=%#llx", i * 8,
                    (unsigned long long)nx_ld64(c, sv + (uint64_t)i * 8));
          fputc('\n', stderr);
          uint64_t fnwant = 0x2a34170ull;
          unsigned found = 0;
          for (uint64_t q = 0x3b00000ull; q + 8 <= 0x3d30000ull && q + 8 <= nx_mem_size; q += 8) {
            uint64_t v = nx_ld64(c, q);
            if (v != fnwant) continue;
            if (found++ < 12) {
              fprintf(stderr, "[cvt] slot=%#llx owner=%#llx fn=%#llx next=%#llx\n",
                      (unsigned long long)q,
                      (unsigned long long)(q >= 8 ? nx_ld64(c, q - 8) : 0ull),
                      (unsigned long long)v,
                      (unsigned long long)nx_ld64(c, q + 8));
              fprintf(stderr, "[cvt] around:");
              for (int z = -8; z <= 8; z++)
                fprintf(stderr, " %+#x:%#llx", z * 8,
                        (unsigned long long)nx_ld64(c, (uint64_t)((int64_t)q + z * 8)));
              fputc('\n', stderr);
            }
          }
          fprintf(stderr, "[cvt] found=%u\n", found);
        }
      }
    }
    if (a == 0x3127fc0ull) {
      static unsigned lw;
      if (lw++ < 48) {
        uint64_t fn = nx_ld64(c, 0x3c7ec28ull);
        fprintf(stderr, "[lwe] wait fn=%#llx x0=%#llx x1=%#llx x2=%#llx lr=%#llx tid=%u st=%u\n",
                (unsigned long long)fn, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned long long)c->x[30], nx_host_tid(),
                (unsigned)nx_ld32(c, 0x3c9f420ull));
      }
    }
    if (a == 0x1e00b70ull || a == 0x1e01124ull) {
      /* Demo102_0 consumer / state-write point: log the flow state word
         [x24+0x480] and x8 (the value stored there). */
      static unsigned cst;
      if (cst++ < 8) {
        uint64_t x24 = c->x[24];
        uint32_t v = (x24 && x24 + 0x484ull <= nx_mem_size)
          ? nx_ld32(c, x24 + 0x480ull) : 0xdeadbeefu;
        fprintf(stderr, "[cst] a=%#llx x8=%#llx x24=%#llx f480=%#x st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[8],
                (unsigned long long)x24, v,
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
      }
    }
    if (a == 0x1e20250ull) {
      /* The sequence installer (writes [scene+0x2a8] at 0x1e205dc).  Log the
         call sites so the boot sequence and the (missing) title-sequence
         installation can be told apart. */
      static unsigned s2c;
      if (s2c++ < 24)
        fprintf(stderr, "[s2c] lr=%#llx x0=%#llx x1=%#llx x2=%#llx st=%u tid=%u\n",
                (unsigned long long)c->x[30], (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[2],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
    if (a == 0x2c4c930ull) {
      /* A17 controlled fix — "state write-back first / re-submission release".
         The scene load task d800 ([scene+0x8d0]) is left at status 3
         ("running") because its synchronous completion delegate
         (0x2c4c8a0 -> 0x1e47a10 -> ... -> 0x1e12210) never returns, so the
         consumer never reaches the 5/6 write-back at 0x2c4aed8/0x2c4afb0.
         The scene handler then re-submits the load request through
         0x2c81820 -> 0x2c4d5c0 -> here; the gate at 0x2c4c9b0 only lets
         states {0,1,6} through (mask 0x43), so status 3 is rejected and the
         handler retries forever (d40 stays 3, stage never advances).
         Write the missing state back (running -> ready) *before* the gate:
         addJob then re-arms the task for the submission that follows, the
         task runs to completion and d40 becomes 6.  Deliberately scoped to
         the scene load task: it is the only task whose delegate is stuck
         ([wb] shows 20/20 other tasks returning and writing v=5), so other
         tasks keep the stock "reject a duplicate submission" semantics.
         This is the controlled form of the ?exp=23 diagnostic write. */
      {
        uint64_t t = c->x[0];
        uint64_t sc = nx_ld64(c, 0x3c9f320ull);
        uint64_t d8 = (sc && sc + 0x8d8ull <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0ull) : 0;
        if (t && t == d8 && t + 0x44ull <= nx_mem_size && nx_ld32(c, t + 0x40ull) == 3) {
          nx_wb_state_n++;
          if (nx_wb_state_n <= 8 || (nx_wb_state_n & 63) == 0)
            fprintf(stderr, "[swb] load task %#llx status 3 -> 1, re-submission released "
                            "st=%u n=%lu tid=%u lr=%#llx\n",
                    (unsigned long long)t, (unsigned)nx_ld32(c, 0x3c9f420ull),
                    nx_wb_state_n, nx_host_tid(), (unsigned long long)c->x[30]);
          nx_st32(c, t + 0x40ull, 1);
        }
      }
      /* Task setup: x0 = task object, x1 = descriptor. Log each distinct
         descriptor once; flag the scene load task. */
      static uint64_t dseen[12]; static unsigned dn;
      uint64_t x0 = c->x[0], x1 = c->x[1];
      uint64_t sc = nx_ld64(c, 0x3c9f320ull);
      uint64_t d8 = (sc && sc + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0ull) : 0;
      int isnew = 1;
      for (unsigned i = 0; i < dn; i++) if (dseen[i] == x1) { isnew = 0; break; }
      if (isnew && dn < 12) { dseen[dn++] = x1; isnew = 2; }
      if (isnew == 2 || x0 == d8) {
        fprintf(stderr, "[lst] task=%#llx d8=%#llx hit=%d desc=%#llx f10=%#llx f18=%#llx f20=%#llx f28=%#llx st=%u lr=%#llx tid=%u\n",
                (unsigned long long)x0, (unsigned long long)d8, x0 == d8,
                (unsigned long long)x1,
                (unsigned long long)(x1 && x1 + 0x30 <= nx_mem_size ? nx_ld64(c, x1 + 0x10) : 0ull),
                (unsigned long long)(x1 && x1 + 0x30 <= nx_mem_size ? nx_ld64(c, x1 + 0x18) : 0ull),
                (unsigned long long)(x1 && x1 + 0x30 <= nx_mem_size ? nx_ld64(c, x1 + 0x20) : 0ull),
                (unsigned long long)(x1 && x1 + 0x30 <= nx_mem_size ? nx_ld64(c, x1 + 0x28) : 0ull),
                (unsigned)nx_ld32(c, 0x3c9f420ull), (unsigned long long)c->x[30], nx_host_tid());
      }
    }
    if (a == 0x2c4cda0ull || a == 0x2c4d0b0ull) {
      /* Log each distinct task object once, plus any hit on the scene load
         task [scene+0x8d0]. */
      static uint64_t seen[12]; static unsigned ns; static unsigned d8hits, d8miss;
      uint64_t x0 = c->x[0];
      uint64_t sc = nx_ld64(c, 0x3c9f320ull);
      uint64_t d8 = (sc && sc + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0ull) : 0;
      int isnew = 1;
      for (unsigned i = 0; i < ns; i++) if (seen[i] == x0) { isnew = 0; break; }
      if (isnew && ns < 12) seen[ns++] = x0;
      if (x0 && x0 == d8) {
        if (d8hits++ < 30)
          fprintf(stderr, "[ldx] D8 a=%#llx x0=%#llx st=%u lr=%#llx tid=%u\n",
                  (unsigned long long)a, (unsigned long long)x0,
                  (unsigned)nx_ld32(c, 0x3c9f420ull), (unsigned long long)c->x[30], nx_host_tid());
      } else if (isnew) {
        d8miss++;
        fprintf(stderr, "[ldx] obj a=%#llx x0=%#llx d8=%#llx st=%u lr=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)x0, (unsigned long long)d8,
                (unsigned)nx_ld32(c, 0x3c9f420ull), (unsigned long long)c->x[30], nx_host_tid());
      }
    }
    { /* Deferred registry dump: sample at the 1st, 20,000th and 100,000th
         override call seen while stage==11, so the enqueue performed by the
         scene engine (which runs after stage 11 begins) is observed. */
      extern int nx_experiments_on;
      static unsigned hits, regd;
      uint32_t st = (0x3c9f420ull + 4 <= nx_mem_size) ? nx_ld32(c, 0x3c9f420ull) : 0xffffffffu;
      if (st == 11) hits++;
      if (st == 11 && regd < 3 && (hits == 1 || hits == 20000 || hits == 100000)) {
        uint64_t rg = nx_ld64(c, 0x3cbf658ull);
        regd++;
        fprintf(stderr, "[regd] #%u hits=%u rg=%#llx\n", regd, hits, (unsigned long long)rg);
        if (rg && rg + 0x198 <= nx_mem_size) {
          uint32_t c184 = nx_ld32(c, rg + 0x184), c188 = nx_ld32(c, rg + 0x188);
          uint64_t arr = nx_ld64(c, rg + 0x190);
          fprintf(stderr, "[regd] obj=%#llx c184=%u c188=%u arr=%#llx exp=%d\n",
                  (unsigned long long)rg, c184, c188, (unsigned long long)arr, nx_experiments_on);
          for (unsigned i = 0; i < c188 && i < 8; i++) {
            uint64_t e = (arr && arr + (i + 1) * 8 <= nx_mem_size) ? nx_ld64(c, arr + i * 8) : 0;
            unsigned f = (e && e + 0x17d <= nx_mem_size) ? nx_ld32(c, e + 0x17c) : 0xdeadbeefu;
            uint64_t q = (e && e + 0x184 <= nx_mem_size) ? nx_ld64(c, e + 0x178) : 0;
            fprintf(stderr, "[regd]  [%u] %#llx vt=%#llx f17c=%#x f178=%#llx\n", i,
                    (unsigned long long)e,
                    (unsigned long long)(e && e + 8 <= nx_mem_size ? nx_ld64(c, e) : 0ull), f,
                    (unsigned long long)q);
            if (e && e + 0x188 <= nx_mem_size) {
              fprintf(stderr, "[regd]   f:");
              for (unsigned k = 0x140; k <= 0x180; k += 8)
                fprintf(stderr, " %#llx", (unsigned long long)nx_ld64(c, e + k));
              fputc('\n', stderr);
            }
          }
          if (0x1131b520ull + 0x210 <= nx_mem_size) {
            uint64_t ldr = nx_ld64(c, 0x1131b520ull + 0x208ull);
            if (ldr && ldr + 0xb8 <= nx_mem_size) {
              fprintf(stderr, "[regd] loader %#llx:", (unsigned long long)ldr);
              for (unsigned k = 0; k < 0xb8; k += 8)
                fprintf(stderr, " %#llx", (unsigned long long)nx_ld64(c, ldr + k));
              fputc('\n', stderr);
            }
          }
          { /* Flow job list: nodes embedded at head+j*stride, base = node -
               stride, next = [node+8], terminator = job+0x148. */
            uint64_t j0 = (arr && arr + 8 <= nx_mem_size) ? nx_ld64(c, arr) : 0;
            if (j0 && j0 + 0x160 <= nx_mem_size) {
              uint64_t head = nx_ld64(c, j0 + 0x150);
              int32_t stride = (int32_t)nx_ld32(c, j0 + 0x15c);
              fprintf(stderr, "[regd] list job=%#llx head=%#llx stride=%d end=%#llx\n",
                      (unsigned long long)j0, (unsigned long long)head, stride,
                      (unsigned long long)(j0 + 0x148));
              uint64_t x = head;
              for (int i = 0; i < 6 && x && x < nx_mem_size && stride > 0 &&
                              x >= (uint64_t)stride; i++) {
                uint64_t base = x - (uint64_t)stride;
                fprintf(stderr, "[regd]  n%d node=%#llx base=%#llx vt=%#llx f8=%#llx f10=%#llx f18=%#llx f20=%#llx f28=%#llx next=%#llx\n",
                        i, (unsigned long long)x, (unsigned long long)base,
                        (unsigned long long)(base + 8 <= nx_mem_size ? nx_ld64(c, base) : 0ull),
                        (unsigned long long)nx_ld64(c, base + 8),
                        (unsigned long long)nx_ld64(c, base + 0x10),
                        (unsigned long long)nx_ld64(c, base + 0x18),
                        (unsigned long long)nx_ld64(c, base + 0x20),
                        (unsigned long long)nx_ld64(c, base + 0x28),
                        (unsigned long long)(x + 0x10 <= nx_mem_size ? nx_ld64(c, x + 8) : 0ull));
                if (x == j0 + 0x148) break;
                x = (x + 0x10 <= nx_mem_size) ? nx_ld64(c, x + 8) : 0;
                if (x == j0 + 0x148) break;
              }
            }
          }
          { /* Scene load task owner/queue: [task+0x20] with node offset at
               +0x24, count +0x20, capacity +0x28, ring array +0x30. */
            uint64_t sc = nx_ld64(c, 0x3c9f320ull);
            uint64_t d8 = (sc && sc + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0ull) : 0;
            if (d8 && d8 + 0x30 <= nx_mem_size) {
              uint64_t own = nx_ld64(c, d8 + 0x20);
              fprintf(stderr, "[regd] d8=%#llx own=%#llx st40=%#x sc8d8=%#llx sc8e0=%#llx sc8e8=%#llx",                      (unsigned long long)d8, (unsigned long long)own,
                      (unsigned)nx_ld32(c, d8 + 0x40),
                      (unsigned long long)(sc + 0x8e8 <= nx_mem_size ? nx_ld64(c, sc + 0x8d8) : 0ull),
                      (unsigned long long)(sc + 0x8e8 <= nx_mem_size ? nx_ld64(c, sc + 0x8e0) : 0ull),
                      (unsigned long long)(sc + 0x8f0 <= nx_mem_size ? nx_ld64(c, sc + 0x8e8) : 0ull));
              if (own && own + 0xa0 <= nx_mem_size) {
                fprintf(stderr, " vt=%#llx c20=%#x off24=%d cap28=%#x arr30=%#llx",
                        (unsigned long long)nx_ld64(c, own),
                        (unsigned)nx_ld32(c, own + 0x20),
                        (int)nx_ld32(c, own + 0x24),
                        (unsigned)nx_ld32(c, own + 0x28),
                        (unsigned long long)nx_ld64(c, own + 0x30));
                int off = (int)nx_ld32(c, own + 0x24);
                if (off > 0 && d8 + (uint64_t)off + 0x18 <= nx_mem_size) {
                  uint64_t nd = d8 + (uint64_t)off;
                  fprintf(stderr, " node=%#llx n0=%#llx n8=%#llx", (unsigned long long)nd,
                          (unsigned long long)nx_ld64(c, nd), (unsigned long long)nx_ld64(c, nd + 8));
                }
              }
              fputc('\n', stderr);
              for (unsigned k = 0; k < 0xa0; k += 8)
                if (own && own + k + 8 <= nx_mem_size)
                  fprintf(stderr, "[regd] own+%#03x %#llx\n", k, (unsigned long long)nx_ld64(c, own + k));
            }
          }
          { /* Objects in the blocking loop: 0xb40fa020 (loop x0) and the
               d800 delegate 0xb3ee53b0 (its vt[0] is what 0x2c4c8a0 calls). */
            uint64_t o1 = 0xb40fa020ull, o2 = 0xb3ee53b0ull;
            uint64_t v1 = (o1 + 8 <= nx_mem_size) ? nx_ld64(c, o1) : 0;
            uint64_t v2 = (o2 + 8 <= nx_mem_size) ? nx_ld64(c, o2) : 0;
            fprintf(stderr, "[regd] o1=%#llx vt=%#llx vt100=%#llx | o2=%#llx vt=%#llx vt0=%#llx\n",
                    (unsigned long long)o1, (unsigned long long)v1,
                    (unsigned long long)(v1 && v1 + 0x108 <= nx_mem_size ? nx_ld64(c, v1 + 0x100) : 0ull),
                    (unsigned long long)o2, (unsigned long long)v2,
                    (unsigned long long)(v2 && v2 + 8 <= nx_mem_size ? nx_ld64(c, v2) : 0ull));
          }
          { /* 0x1e479e0: [0xb3ea3918+0x58] -> vt[+0x10] is the last call before
               the consumer's status write; dump it. */
            uint64_t tg = 0xb3ea3918ull;
            uint64_t s = (tg + 0x60 <= nx_mem_size) ? nx_ld64(c, tg + 0x58) : 0;
            uint64_t sv = (s && s + 8 <= nx_mem_size) ? nx_ld64(c, s) : 0;
            fprintf(stderr, "[regd] sig=%#llx vt=%#llx vt10=%#llx\n",
                    (unsigned long long)s, (unsigned long long)sv,
                    (unsigned long long)(sv && sv + 0x18 <= nx_mem_size ? nx_ld64(c, sv + 0x10) : 0ull));
            if (s && s + 0x20 <= nx_mem_size) {
              uint64_t t = nx_ld64(c, s + 8), fn = nx_ld64(c, s + 0x10), fl = nx_ld64(c, s + 0x18);
              uint64_t tgt = 0, tv = (t && t + 8 <= nx_mem_size) ? nx_ld64(c, t) : 0;
              if (fl & 1) tgt = (tv && fn + 8 <= 0x2000 && tv + fn + 8 <= nx_mem_size) ? nx_ld64(c, tv + fn) : 0;
              else tgt = fn;
              fprintf(stderr, "[regd] sigd=%#llx t=%#llx fn=%#llx fl=%#llx tvt=%#llx tgt=%#llx\n",
                      (unsigned long long)s, (unsigned long long)t, (unsigned long long)fn,
                      (unsigned long long)fl, (unsigned long long)tv, (unsigned long long)tgt);
            }
          }
          if (0x3ca51d0ull + 8 <= nx_mem_size) {
            uint64_t sm = nx_ld64(c, 0x3ca51d0ull);
            uint64_t mg = nx_ld64(c, 0x3d20f28ull);
            fprintf(stderr, "[regd] smgr=%#llx sm60=%#x mg=%#llx mgvt=%#llx:", (unsigned long long)sm,
                    (unsigned)(sm && sm + 0x64 <= nx_mem_size ? nx_ld32(c, sm + 0x60) : 0xffffffffu),
                    (unsigned long long)mg,
                    (unsigned long long)(mg && mg + 8 <= nx_mem_size ? nx_ld64(c, mg) : 0ull));
            if (sm && sm + 0x78 <= nx_mem_size)
              for (unsigned k = 0; k < 0x78; k += 8)
                fprintf(stderr, " %#llx", (unsigned long long)nx_ld64(c, sm + k));
            fputc('\n', stderr);
          }
        }
      }
    }
  }
  { /* TEMP DEBUG (exp=16): the loader step passes target 0x3ca38a0, but the
       base-Job matcher 0x25d4460 only accepts 0x3ca49c8/0x3ca38b0. Force the
       match to test whether the applet-identity gate is what blocks loading. */
    extern int nx_experiments_on;
    if ((nx_experiments_on == 16 || nx_experiments_on == 20) && a == 0x25d4460ull && c->x[1] == 0x3ca38a0ull) {
      static unsigned e16;
      if (e16++ < 20)
        fprintf(stderr, "[exp16] matcher x0=%#llx x1=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[30], nx_host_tid());
      c->x[0] = 1; return 1;
    }
  }
  { /* TEMP DEBUG: request-Job subclass methods (poll and step slots). */
    if (a == 0x226de70ull || a == 0x25d3520ull || a == 0x226dfa0ull ||
        a == 0x226e040ull || a == 0x25d4460ull || a == 0x25d4600ull) {
      static unsigned jc;
      if (jc++ < 60)
        fprintf(stderr, "[jcall] a=%#llx x0=%#llx x1=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[1], (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: load orchestrator entry with its descriptor argument. */
    if (a == 0x28344c0ull) {
      static unsigned oc;
      if (oc++ < 8) {
        uint64_t d = c->x[0];
        uint64_t v = 0, n = 0, f = 0; uint32_t u = 0xffffffffu;
        if (d + 0x58ull <= nx_mem_size) {
          v = nx_ld64(c, d + 0x28ull);
          n = nx_ld64(c, d + 0x40ull);
          f = nx_ld64(c, d + 0x48ull);
          u = *(const uint16_t *)(nx_mem + nx_g2p(d + 0x50ull, 2, c->pc));
        }
        fprintf(stderr, "[orc] d=%#llx x1=%#llx x2=%#llx lr=%#llx tid=%u | v28=%#llx n40=%#llx f48=%#llx u50=%#x\n",
                (unsigned long long)d, (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned long long)c->x[30],
                nx_host_tid(), (unsigned long long)v, (unsigned long long)n,
                (unsigned long long)f, u);
      }
    }
  }
  { /* TEMP DEBUG: command-node step handler (registry notify). */
    if (a == 0x29307e0ull) {
      static unsigned nst;
      if (nst++ < 40)
        fprintf(stderr, "[nstep] x0=%#llx x1=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: command-node completion setters (progress=1.0 / clear). */
    if (a == 0x2930580ull || a == 0x29305a0ull) {
      static unsigned ns;
      if (ns++ < 40)
        fprintf(stderr, "[nset] a=%#llx x0=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: command-processor continuation points and their results. */
    if (a == 0x2930664ull || a == 0x2930680ull) {
      static unsigned pr;
      if (pr++ < 80)
        fprintf(stderr, "[pollr] a=%#llx x0=%#llx x8=%#llx x22=%#llx x24=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)c->x[0],
                (unsigned long long)c->x[8], (unsigned long long)c->x[22],
                (unsigned long long)c->x[24], nx_host_tid());
    }
  }
  { /* TEMP DEBUG: latch the system object ([0x3cc4a40]) address as soon as it
       exists, so the dynamic store watch covers its whole lifetime. */
    extern uint64_t nx_w_dyn;
    static unsigned poll;
    { extern uint64_t nx_w_lp;
      static unsigned pl;
      if (!nx_w_lp && (++pl & 511) == 0) {
        uint64_t o = nx_ld64(c, 0x3d1fd78ull);
        if (o && o + 0x2a0 <= nx_mem_size) {
          nx_w_lp = o;
          fprintf(stderr, "[lp] watch=%#llx\n", (unsigned long long)o);
        }
      } }
    if (!nx_w_dyn && (++poll & 1023) == 0) {
      uint64_t o = nx_ld64(c, 0x3cc4a40ull);
      if (o && o + 0x100 <= nx_mem_size) {
        nx_w_dyn = o;
        fprintf(stderr, "[dw] early watch base=%#llx\n", (unsigned long long)o);
      }
    }
  }
  if (a >= 0x407b5f0ull && a < 0x407d500ull) { /* TEMP DEBUG: nn::applet library-applet SDK calls */
    static unsigned apn; if (apn++ < 64)
      fprintf(stderr, "[app] a=%#llx x0=%#llx x1=%#llx x2=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[0],
              (unsigned long long)c->x[1], (unsigned long long)c->x[2],
              (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x2bfd810ull) { /* TEMP DEBUG: state-5 container lookup */
    { extern uint64_t nx_w_q;
      if (c->x[0] && !nx_w_q) { nx_w_q = c->x[0];
        fprintf(stderr, "[qw2] queue watch=%#llx\n", (unsigned long long)c->x[0]); } }
    static unsigned qn;
    if (qn < 40) {
      qn++;
      uint64_t n2 = c->x[2];
      fprintf(stderr, "[s5] x0=%#llx x1=%#llx x2=%#llx x3=%#llx f74=%#x tid=%u\n",
              (unsigned long long)c->x[0], (unsigned long long)c->x[1],
              (unsigned long long)n2, (unsigned long long)c->x[3],
              (unsigned)(n2 && n2 + 0x78 <= nx_mem_size ? nx_ld32(c, n2 + 0x74) : 0xffffffffu),
              nx_host_tid());
    }
  }
  if (a == 0x1e07b90ull && (nx_experiments_on == 15 || nx_experiments_on == 24)) {
    static unsigned sgb;
    uint64_t o = c->x[0];
    if (sgb++ < 24)
      fprintf(stderr, "[sgb] x0=%#llx s438=%u s8c9=%u st=%u x1=%#llx x2=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)o,
              (unsigned)(o && o + 0x43c <= nx_mem_size ? nx_ld32(c, o + 0x438) : 0xffffffffu),
              (unsigned)(o && o + 0x8ca <= nx_mem_size ? nx_ld32(c, o + 0x8c9) : 0xffffffffu),
              (unsigned)nx_ld32(c, 0x3c9f420ull),
              (unsigned long long)c->x[1], (unsigned long long)c->x[2],
              (unsigned long long)c->x[30], nx_host_tid());
  }
  if (nx_experiments_on == 1 && a == 0x1e07b90ull) {
    /* TEMP DEBUG: experiment — the scene's [x0+0x8c9] self-block. The loader
       clears it only in state 12; state 11 needs it zero to call 0x1e10470. */
    uint32_t st0 = nx_ld32(c, 0x3c9f420ull);
    if (st0 == 11 && c->x[0] && c->x[0] + 0x8ca <= nx_mem_size &&
        nx_ld8(c, c->x[0] + 0x8c9)) {
      static unsigned h3;
      if (h3++ < 8)
        fprintf(stderr, "[hack3] scene=%#llx s8c9 1->0\n", (unsigned long long)c->x[0]);
      nx_st8(c, c->x[0] + 0x8c9, 0);
    }
  }
  if ((nx_experiments_on == 1 || nx_experiments_on == 17 || nx_experiments_on == 19 || nx_experiments_on == 20 || nx_experiments_on == 23 || nx_experiments_on == 24 || nx_experiments_on == 25 || nx_experiments_on == 26) && a == 0x1e07b90ull) { /* TEMP DEBUG: experiment — march the stage loader
       through states 4..9 when a state sits for 4000 pumps (the guest waits on
       tile background / queue producers that never run in this build). */
    uint32_t st = nx_ld32(c, 0x3c9f420ull);
    static uint32_t sst = 0xffffffffu;
    static unsigned sn;
    if (st != sst) { sst = st; sn = 0; }
    unsigned thr = (st <= 5) ? 2500u : (st <= 10 ? 400u : 0u);
    if (thr && st >= 4 && ++sn == thr) {
      uint64_t tile = nx_ld64(c, 0x3cc4b28ull);
      fprintf(stderr, "[hack2] force state %u -> %u tile=%#llx\n",
              (unsigned)st, (unsigned)(st + 1), (unsigned long long)tile);
      nx_st32(c, 0x3c9f420ull, st + 1);
      sst = st + 1; sn = 0;
    }
  }
  if (a == 0x2253ce0ull) { /* TEMP DEBUG: member-function delegate thunk */
    static unsigned dg;
    uint64_t d = c->x[0];
    if (d && d + 0x20 <= nx_mem_size) {
      uint64_t obj = nx_ld64(c, d + 8);
      uint64_t slot = nx_ld64(c, d + 0x10);
      uint64_t tag = nx_ld64(c, d + 0x18);
      uint64_t tgt = 0;
      if (obj && tag & 1 && obj + 8 <= nx_mem_size && (obj & 7) == 0) {
        uint64_t vt = nx_ld64(c, obj);
        tgt = (vt && slot < 0x1000) ? nx_ld64(c, vt + slot) : 0;
      } else if (tag & 1) {
        tgt = slot; /* virtual, vtable unavailable */
      } else {
        tgt = slot;
      }
      nx_dlg_tgt = tgt;
      nx_dlg_this = obj + (tag >> 1);
      { /* TEMP DEBUG: always log non-flow delegates (d40 completion path). */
        static unsigned dnx;
        int is_flow = (obj == 0x1131b520ull);
        if ((!is_flow && dnx++ < 120) || (is_flow && dg < 40)) {
          if (is_flow) dg++;
          fprintf(stderr, "[dlg]%s d=%#llx obj=%#llx slot=%#llx tag=%#llx tgt=%#llx this=%#llx tid=%u\n",
                  is_flow ? "" : "*",
                  (unsigned long long)d, (unsigned long long)obj,
                  (unsigned long long)slot, (unsigned long long)tag,
                  (unsigned long long)tgt, (unsigned long long)nx_dlg_this,
                  nx_host_tid());
        }
      }
    }
  }
  if (a == 0x259b260ull || a == 0x259b870ull || a == 0x259b9a0ull || a == 0x259b9d0ull) {
    static unsigned tm;
    if (tm++ < 120)
      fprintf(stderr, "[tmo] a=%#llx this=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[0],
              (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x1e3deccull || a == 0x1e3de3cull || a == 0x1e3a4dcull || a == 0x1e3a4f4ull || a == 0x1e3de0cull ||
      a == 0x1e3a3dcull || a == 0x1e3a3f8ull || a == 0x1e3a4d8ull) { /* TEMP DEBUG: flow loader continue path */
    static unsigned fc;
    if (fc++ < 120) {
      uint64_t y = nx_ld64(c, 0x3cd1000ull + 1424ull);
      uint64_t z = (y && y + 48 <= nx_mem_size) ? nx_ld64(c, y + 40) : 0;
      uint64_t v148 = (z && z + 152 <= nx_mem_size) ? nx_ld32(c, z + 148) : 0xffffffffu;
      uint32_t st = 0xffffffffu;
      if (0x1131b520ull + 0x210 <= nx_mem_size) {
        uint64_t l = nx_ld64(c, 0x1131b520ull + 0x208ull);
        if (l && l + 0xa0 <= nx_mem_size) st = nx_ld32(c, l + 0x9c);
      }
      fprintf(stderr, "[fl] a=%#llx x8=%#llx x19=%#llx x20=%#llx x21=%#llx x22=%#llx x25=%#llx y=%#llx z=%#llx v148=%#llx l9c=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)c->x[8],
              (unsigned long long)c->x[19], (unsigned long long)c->x[20],
              (unsigned long long)c->x[21], (unsigned long long)c->x[22],
              (unsigned long long)c->x[25],
              (unsigned long long)y, (unsigned long long)z, (unsigned long long)v148,
              st, nx_host_tid());
      { static unsigned od;
        uint64_t o19 = c->x[19], o22 = c->x[22];
        if (a == 0x1e3de0cull && od++ < 2) {
          if (o19 && o19 + 0x40 <= nx_mem_size) {
            fprintf(stderr, "[fl] x19=%#llx fields:", (unsigned long long)o19);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + o19 + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
          if (o22 && o22 + 0x40 <= nx_mem_size) {
            fprintf(stderr, "[fl] x22=%#llx fields:", (unsigned long long)o22);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + o22 + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
        } }
      { static unsigned wd2;
        uint64_t w = c->x[22] ? c->x[22] + 0x28ull : 0;
        if (a == 0x1e3de0cull && w && w + 0x60 <= nx_mem_size && wd2++ < 2) {
          fprintf(stderr, "[fl] item=%#llx fields:", (unsigned long long)w);
          for (int i = 0; i < 12; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + w + (uint64_t)i * 8)));
          fputc('\n', stderr);
        } }
      { static unsigned zd;
        if (z && z + 0x60 <= nx_mem_size && zd++ < 2) {
          fprintf(stderr, "[fl] z fields:");
          for (int i = 0; i < 12; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + z + (uint64_t)i * 8)));
          fputc('\n', stderr);
          if (y && y + 0x60 <= nx_mem_size) {
            fprintf(stderr, "[fl] y fields:");
            for (int i = 0; i < 12; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + y + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
        } }
    }
  }
  if (a == 0x23a03d0ull) { /* TEMP DEBUG: Job::Wait entry — children and their events */
    static unsigned wn;
    uint64_t par = c->x[0];
    if (par && par + 0x88 <= nx_mem_size) {
      uint32_t n = nx_ld32(c, par + 0x78);
      uint64_t arr = nx_ld64(c, par + 0x80);
      int pend = -1; uint32_t pw = 0; uint64_t pc = 0;
      if (n > 0 && n < 64 && arr && arr + (uint64_t)n * 8 <= nx_mem_size) {
        for (uint32_t i = 0; i < n; i++) {
          uint64_t ch = nx_ld64(c, arr + (uint64_t)i * 8);
          if (ch && ch + 0x174 <= nx_mem_size) {
            uint32_t w = nx_ld32(c, ch + 0x170);
            if (w != 2 && pend < 0) { pend = (int)i; pw = w; pc = ch; }
          }
        }
      }
      uint32_t stage = nx_ld32(c, 0x3c9f420ull);
      if (pend >= 0 && stage >= 4 && wn++ < 400)
        fprintf(stderr, "[wait] par=%#llx n=%u pend=%d child=%#llx word=%#x st100=%u cnt120=%u tid=%u lr=%#llx\n",
                (unsigned long long)par, n, pend, (unsigned long long)pc, pw,
                nx_ld32(c, pc + 0x100), nx_ld32(c, pc + 0x120),
                nx_host_tid(), (unsigned long long)c->x[30]);
    }
  }
  if (a == 0x2c4f380ull) { /* TEMP DEBUG: worker command handler (load jobs) */
    static unsigned cm;
    uint64_t th = c->x[0];
    if ((th == 0x1486c390ull || th == 0x1496d390ull) &&
        th + 0x190 <= nx_mem_size && cm++ < 120) {
      fprintf(stderr, "[cmd] job=%#llx cmd=%#llx state100=%u flag184=%u cnt120=%u tid=%u\n",
              (unsigned long long)th, (unsigned long long)c->x[1],
              nx_ld32(c, th + 0x100), nx_ld32(c, th + 0x184), nx_ld32(c, th + 0x120),
              nx_host_tid());
    }
  }
  if (a == 0x23a0730ull) { /* TEMP DEBUG: Job::RunTasks (load jobs, log count changes) */
    static unsigned rn;
    static uint32_t last1 = 0xffffffffu, last2 = 0xffffffffu;
    uint64_t th = c->x[0];
    if ((th == 0x1486c390ull || th == 0x1496d390ull) && th + 0x130 <= nx_mem_size) {
      uint32_t cnt = nx_ld32(c, th + 0x120);
      uint32_t *last = (th == 0x1486c390ull) ? &last1 : &last2;
      if (cnt != *last && rn++ < 200) {
        *last = cnt;
        uint64_t arr = nx_ld64(c, th + 0x110);
        fprintf(stderr, "[run] job=%#llx state100=%u count120=%u w128=%u arr110=%#llx tid=%u lr=%#llx\n",
                (unsigned long long)th, nx_ld32(c, th + 0x100), cnt,
                nx_ld32(c, th + 0x128), (unsigned long long)arr,
                nx_host_tid(), (unsigned long long)c->x[30]);
        if (arr && arr + 64 <= nx_mem_size && rn < 40) {
          fprintf(stderr, "[run] tasks:");
          for (int ti = 0; ti < 8; ti++) {
            uint64_t tp = nx_ld64(c, arr + (uint64_t)ti * 8);
            uint64_t vt = (tp && tp + 8 <= nx_mem_size) ? nx_ld64(c, tp) : 0;
            fprintf(stderr, " [%d]=%#llx(vt=%#llx)", ti, (unsigned long long)tp, (unsigned long long)vt);
          }
          fputc('\n', stderr);
        }
      }
    }
  }
  if (a == 0x226dbb0ull) { /* TEMP DEBUG: Job::TryStart(item, urgent) */
    static unsigned ts;
    if (ts++ < 400) {
      uint64_t th = c->x[0];
      uint32_t st = 0; uint64_t want = 0;
      if (th && th + 0xd0 <= nx_mem_size) { st = nx_ld32(c, th + 212); want = nx_ld64(c, th + 200); }
      fprintf(stderr, "[ts] job=%#llx item=%#llx urg=%#llx state=%u want=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)th, (unsigned long long)c->x[1],
              (unsigned long long)c->x[2], st, (unsigned long long)want,
              (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  if (a == 0x3128a80ull) { /* TEMP DEBUG: TrySendMessageQueue */
    static unsigned mqt;
    uint64_t q = c->x[0], item = c->x[1];
    if (q >= 0x10000ull && mqt++ < 300)
      fprintf(stderr, "[mq] trysend q=%#llx item=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)q, (unsigned long long)item,
              (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x3128a90ull || a == 0x31282e0ull) { /* TEMP DEBUG: Send/JamMessageQueue */
    static unsigned mq;
    uint64_t q = c->x[0], item = c->x[1];
    if (q >= 0x10000ull && mq++ < 300)
      fprintf(stderr, "[mq] %s q=%#llx item=%#llx lr=%#llx tid=%u\n",
              a == 0x3128a90ull ? "send" : "jam", (unsigned long long)q,
              (unsigned long long)item, (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x3128a60ull || a == 0x3128a70ull) { /* TEMP DEBUG: Receive/TryReceiveMessageQueue */
    static unsigned mqr;
    uint64_t q = c->x[1];
    if (q >= 0x10000ull && mqr++ < 300)
      fprintf(stderr, "[mq] %s q=%#llx out=%#llx lr=%#llx tid=%u\n",
              a == 0x3128a60ull ? "recv" : "tryrecv", (unsigned long long)q,
              (unsigned long long)c->x[0], (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x31280b0ull || a == 0x31280c0ull) { /* TEMP DEBUG: LightEvent init/signal */
    static unsigned li, ls;
    static uint64_t seen_i[128], seen_s[128];
    static int ni, ns_i;
    uint64_t ev = c->x[0];
    int heap = (ev >= 0x14000000ull && ev < 0x1b000000ull) ||
               (ev >= 0xa0000000ull && ev < 0xb0000000ull);
    if (a == 0x31280b0ull) {
      int dup = 0;
      for (int i = 0; i < ni; i++) if (seen_i[i] == ev) dup = 1;
      if (!dup && heap && ni < 128) { seen_i[ni++] = ev;
        fprintf(stderr, "[lev] init ev=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)ev, (unsigned long long)c->x[30], nx_host_tid()); }
      else if (!heap && li++ < 20)
        fprintf(stderr, "[lev] init(static) ev=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)ev, (unsigned long long)c->x[30], nx_host_tid());
    } else {
      static uint32_t seen_n[128];
      int idx = -1;
      for (int i = 0; i < ns_i; i++) if (seen_s[i] == ev) { idx = i; break; }
      if (idx < 0 && heap && ns_i < 128) { seen_s[ns_i] = ev; seen_n[ns_i] = 0; idx = ns_i++; }
      if (idx >= 0 && heap && seen_n[idx] < 8) {
        seen_n[idx]++;
        fprintf(stderr, "[lev] sig#%u ev=%#llx lr=%#llx tid=%u\n",
                seen_n[idx] - 1, (unsigned long long)ev,
                (unsigned long long)c->x[30], nx_host_tid());
      } else if (!heap && ls++ < 20)
        fprintf(stderr, "[lev] sig(static) ev=%#llx lr=%#llx tid=%u\n",
                (unsigned long long)ev, (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  if (a == 0x3128220ull && c->x[30] == 0x23a0434ull) { /* TEMP DEBUG: job enqueue (child wait loop only) */
    static unsigned en;
    if (en++ < 400) {
      uint64_t child = c->x[0];
      uint32_t st = 0, ev = 0;
      if (child && child + 0x180 <= nx_mem_size) {
        st = nx_ld32(c, child + 0x9c);
        ev = nx_ld32(c, child + 0x170);
      }
      fprintf(stderr, "[enq] child=%#llx arg=%#llx st=%#x ev=%#x lr=%#llx tid=%u\n",
              (unsigned long long)child, (unsigned long long)c->x[1], st, ev,
              (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  if (a == 0x3128c80ull && c->x[30] == 0x23a0440ull) { /* TEMP DEBUG: child-job wait (child wait loop only) */
    static unsigned jw;
    if (jw++ < 400) {
      uint64_t ev = c->x[0];
      uint64_t child = ev - 0x170;
      uint32_t st = 0, w = 0;
      if (child + 0x180 <= nx_mem_size) {
        st = nx_ld32(c, child + 0x9c);
        w = nx_ld32(c, ev);
      }
      fprintf(stderr, "[jw] child=%#llx ev=%#llx st=%#x word=%#x par=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)child, (unsigned long long)ev, st, w,
              (unsigned long long)c->x[1], (unsigned long long)c->x[30], nx_host_tid());
      if (w != 2 && nx_w_ev != ev) { nx_w_ev = ev; nx_w_evn = 0; }
    }
  }
  if (a == 0x205f300ull || a == 0x2062f94ull || a == 0x205f32cull) { /* TEMP DEBUG: scene manager branches */
    if (nx_ld32(c, 0x3c9f420ull) == 4) {
      static unsigned sm;
      if (sm++ < 60) {
        uint64_t o = c->x[0];
        uint32_t b1a59 = 0xffffffffu;
        if (o && o + 0x1a5aull <= nx_mem_size) b1a59 = nx_ld8(c, o + 0x1a59ull);
        fprintf(stderr, "[sm] a=%#llx obj=%#llx b1a59=%#x lr=%#llx tid=%u\n",
                (unsigned long long)a, (unsigned long long)o, b1a59,
                (unsigned long long)c->x[30], nx_host_tid());
      }
    }
  }
  if (a == 0x1e3a2f0ull || a == 0x1e3a4d8ull || a == 0x1e3a4f4ull) { /* TEMP DEBUG: flow step branch */
    uint32_t stx = nx_ld32(c, 0x3c9f420ull);
    uint64_t fl = 0x1131b520ull;
    uint32_t f2 = 0xffffffffu, l9 = 0xffffffffu;
    if (fl + 0x204ull <= nx_mem_size) f2 = nx_ld8(c, fl + 0x200ull);
    uint64_t ld = (fl + 0x210ull <= nx_mem_size) ? nx_ld64(c, fl + 0x208ull) : 0;
    if (ld && ld + 0xa0ull <= nx_mem_size) l9 = nx_ld32(c, ld + 0x9cull);
    static unsigned h9a, h9b, h9t;
    int is_tr = (a == 0x1e3a4d8ull);
    int is_tail = (a == 0x1e3a4f4ull);
    if (stx == 4 && ((is_tr && h9b++ < 60) || (is_tail && h9t++ < 5) ||
                     (l9 == 0 && h9a++ < 20)))
      fprintf(stderr, "[h9] a=%#llx f200=%u l9c=%u lr=%#llx tid=%u\n",
              (unsigned long long)a, f2, l9,
              (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x1dfd8b0ull) { /* TEMP DEBUG: loader tick entry (state-4 sample) */
    static unsigned tk;
    uint32_t st = nx_ld32(c, 0x3c9f420ull);
    if (st == 4 && tk < 20) {
      uint64_t ctx = c->x[0];
      uint32_t f18 = (ctx && ctx + 0x40 <= nx_mem_size) ? nx_ld32(c, ctx + 0x18) : 0xdeadbeef;
      uint64_t f0 = ctx ? nx_ld64(c, ctx) : 0;
      fprintf(stderr, "[ldtk] n=%u ctx=%#llx vt=%#llx f18=%#x st=%u lr=%#llx tid=%u\n",
              tk, (unsigned long long)ctx, (unsigned long long)f0, f18,
              (unsigned)st, (unsigned long long)c->x[30], nx_host_tid());
      tk++;
    }
  }
  if (a == 0x1df2bb0ull) { /* TEMP DEBUG: sequence tick state near the request */
    static unsigned tk;
    uint32_t seq = nx_ld32(c, 0x3c9f32cull);
    uint32_t stp = nx_ld32(c, 0x3c9f328ull);
    if ((seq >= 0x50 || stp) && tk++ < 160)
      fprintf(stderr, "[seq] tick seq=%#x step=%#x x19=%#llx tid=%u\n",
              seq, stp, (unsigned long long)c->x[19], nx_host_tid());
  }
  if (a == 0x1e011b0ull) { /* TEMP DEBUG: applet session update entry */
    static unsigned ap;
    if (ap++ < 12)
      fprintf(stderr, "[seq] applet lr=%#llx x0=%#llx tid=%u\n",
              (unsigned long long)c->x[30], (unsigned long long)c->x[0], nx_host_tid());
  }
  if (a == 0x1def180ull) { /* TEMP DEBUG: generic wrapper entry */
    static unsigned wv2;
    if (wv2++ < 6) {
      uint64_t w = c->x[0];
      uint64_t vt = (w && w + 8 <= nx_mem_size) ? nx_ld64(c, w) : 0;
      uint64_t obj = (w && w + 0x18 <= nx_mem_size) ? nx_ld64(c, w + 0x10) : 0;
      fprintf(stderr, "[seq] wrap vt=%#llx obj=%#llx lr=%#llx tid=%u\n",
              (unsigned long long)vt, (unsigned long long)obj,
              (unsigned long long)c->x[30], nx_host_tid());
    }
  }
  if (a == 0x1e0b330ull) { /* TEMP DEBUG: scene manager request calls */
    { extern int nx_req_seen; if ((int32_t)c->x[0] == -99) nx_req_seen = 1; }
    static unsigned rq;
    if (rq++ < 40)
      fprintf(stderr, "[req] w0=%d w1=%#x lr=%#llx tid=%u\n",
              (int)c->x[0], (unsigned)c->x[1], (unsigned long long)c->x[30], nx_host_tid());
  }
  if (a == 0x1e0c130ull) { /* TEMP DEBUG: scene-switch chain entry */
    static unsigned cn;
    if (cn++ < 40) {
      uint64_t sc = c->x[0];
      uint64_t d0 = (sc && sc + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc + 0x8d0) : 0;
      fprintf(stderr, "[t11] chain x0=%#llx x1=%#x x2=%#x b40b=%u e5=%u e6=%u d8d0=%#llx d40=%#x f404=%#x f438=%u f43c=%u\n",
              (unsigned long long)sc, (unsigned)c->x[1], (unsigned)c->x[2],
              (unsigned)nx_ld8(c, 0x3c9f40bull),
              (unsigned)(sc && sc + 0x6e6 <= nx_mem_size ? nx_ld8(c, sc + 0x6e5) : 0xff),
              (unsigned)(sc && sc + 0x6e7 <= nx_mem_size ? nx_ld8(c, sc + 0x6e6) : 0xff),
              (unsigned long long)d0,
              (unsigned)(d0 && d0 + 0x44 <= nx_mem_size ? nx_ld32(c, d0 + 0x40) : 0xffffffffu),
              (unsigned)nx_ld32(c, 0x3c9f404ull),
              (unsigned)nx_ld32(c, 0x3c9f438ull),
              (unsigned)nx_ld32(c, 0x3c9f43cull));
      { extern uint64_t nx_w_d8;
        if (d0 && !nx_w_d8 && d0 + 0x90 <= nx_mem_size) {
          nx_w_d8 = d0;
          fprintf(stderr, "[d8] watch=%#llx\n", (unsigned long long)d0);
        } }
    }
  }
  if (a == 0x1e10470ull) { /* TEMP DEBUG: scene-switch handler entry state */
    static unsigned t11n;
    if (t11n++ < 60) {
      uint64_t p0 = nx_ld64(c, 0x3ca51d0ull);
      uint64_t req = nx_ld64(c, 0x3c9ed98ull);
      fprintf(stderr, "[t11] x0=%#llx p0=%#llx p0_3c=%#x gate3c9fd98=%#x req=%#llx req0=%#x 8c9=%#x\n",
              (unsigned long long)c->x[0], (unsigned long long)p0,
              (unsigned)(p0 && p0 + 0x40 <= nx_mem_size ? nx_ld32(c, p0 + 0x3c) : 0xffffffffu),
              (unsigned)nx_ld8(c, 0x3c9fd98ull), (unsigned long long)req,
              (unsigned)(req && req < nx_mem_size ? nx_ld8(c, req) : 0xff),
              (unsigned)(nx_ld64(c, 0x3c9f320ull) && nx_ld64(c, 0x3c9f320ull) + 0x8ca <= nx_mem_size
                         ? nx_ld8(c, nx_ld64(c, 0x3c9f320ull) + 0x8c9) : 0xff));
    }
  }
  if ((nx_experiments_on == 1 || nx_experiments_on == 17 || nx_experiments_on == 19 || nx_experiments_on == 20 || nx_experiments_on == 23) && a == 0x1df4eb0ull) { /* TEMP DEBUG: experiment — the tile-background creator bails
       when [0x3cc4a40]+0xd0 < 0x200; raise it to see if that is the only gate. */
    uint64_t o = nx_ld64(c, 0x3cc4a40ull);
    if (o && o + 0xd4 <= nx_mem_size) {
      uint32_t v = nx_ld32(c, o + 0xd0);
      if (v < 0x200) {
        nx_st32(c, o + 0xd0, 0x400);
        static unsigned hn; if (hn++ < 8)
          fprintf(stderr, "[hack] tb gate %u -> 0x400 tid=%u\n", v, nx_host_tid());
      }
    }
  }
  if (a == 0x1df2f00ull) { nx_app_scene = c->x[0]; nx_app_calls++; nx_app_lr = c->x[30]; nx_app_obj = c->x[0]; } /* TEMP DEBUG */
  if (a == 0x1df2bb0ull) { nx_seq_calls++; nx_seq_lr = c->x[30]; } /* TEMP DEBUG */
  if (a == 0x1def180ull) { /* TEMP DEBUG: the generic update wrapper around the sequence tick. */
    extern uint64_t nx_w_wrap;
    nx_wrap_vt = nx_ld64(c, c->x[0]);
    nx_wrap_sub = nx_ld64(c, c->x[0] + 8);
    if (c->x[0] && !nx_w_wrap) {
      nx_w_wrap = c->x[0];
      fprintf(stderr, "[ww] wrap=%#llx vt=%#llx sub=%#llx\n",
              (unsigned long long)c->x[0], (unsigned long long)nx_wrap_vt,
              (unsigned long long)nx_wrap_sub);
    }
  }
  if (a == 0x2c8b190ull) nx_latch_cb++;  /* TEMP DEBUG */
  if (a == 0x1e0b330ull) { nx_evt_calls++; nx_evt_w0 = c->x[0]; nx_evt_w1 = c->x[1];
    /* Bounded: the scene-request/event handler's call site shows which
       subsystem produces the -99 request (the boot sequence installer). */
    static unsigned evn;
    if (evn++ < 8)
      fprintf(stderr, "[evt] w0=%#llx w1=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)c->x[0], (unsigned long long)c->x[1],
              (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    { /* One-shot scene-manager snapshot at the -99 install: does it hold the
         Demo102_0 request, and which fields change? */
      static unsigned mgn;
      if (!mgn) {
        mgn = 1;
        uint64_t mg = nx_ld64(c, 0x3c9ed98ull);
        fprintf(stderr, "[mg] mgr=%#llx:", (unsigned long long)mg);
        for (int i = 0; i < 20 && mg && mg + (uint64_t)(i + 1) * 8 <= nx_mem_size; i++)
          fprintf(stderr, " %#llx", (unsigned long long)nx_ld64(c, mg + (uint64_t)i * 8));
        fputc('\n', stderr);
      }
    }
  } /* TEMP DEBUG */
  if (a == 0x1e200d0ull) nx_sc_calls++; /* TEMP DEBUG */
  { /* TEMP DEBUG: startup-flow / scene / job-manager entry probes.
       nx_override is reached through the dispatcher for every call target, so
       function entries can be observed even when they contain no branch. */
    static uint64_t last_st, last_jm;
    if (a == 0x1df2f00ull && nx_read_counter() - last_st > 19200000ull) {
      last_st = nx_read_counter();
      uint64_t sc = c->x[0];
      char nm[20] = {0};
      uint64_t step = 0;
      if (sc && sc + 0x730 <= nx_mem_size) step = nx_ld64(c, sc + 0x728);
      if (step && step + 20 <= nx_mem_size)
        for (int i = 0; i < 19; i++) {
          uint8_t b = nx_ld8(c, step + i);
          if (!b) break;
          nm[i] = (b >= 0x20 && b < 0x7f) ? (char)b : '.';
        }
      fprintf(stderr, "[sm] tid=%u%s sc=%#llx state=%#x state2=%#x b330=%u b348=%u "
                      "b370=%u step=\"%s\" o1=%#llx o1_280=%#x o2=%#llx a8=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)sc, (unsigned)nx_ld32(c, 0x3c9f328ull),
              (unsigned)nx_ld32(c, 0x3c9f32cull),
              (unsigned)nx_ld8(c, 0x3c9f330ull), (unsigned)nx_ld8(c, 0x3c9f348ull),
              (unsigned)nx_ld8(c, 0x3c9f370ull), nm,
              (unsigned long long)nx_ld64(c, 0x3ccfb50ull),
              (unsigned)nx_ld8(c, nx_ld64(c, 0x3ccfb50ull) + 0x280),
              (unsigned long long)nx_ld64(c, 0x3ca3e48ull),
              (unsigned long long)(sc ? nx_ld64(c, sc + 0x2a8) : 0));
    }
    if (a == 0x1e3a2f0ull) { /* TEMP DEBUG: flow machine entry, 1/s. */
      static uint64_t last_fl;
      uint64_t now = nx_read_counter();
      if (now - last_fl > 19200000ull) {
        last_fl = now;
        extern uint64_t nx_flow_fail_pc, nx_flow_fail_w0, nx_flow_fail_x8,
                        nx_flow_fail_x19;
        extern unsigned nx_flow_fail_n;
        uint64_t o = c->x[0];
        uint32_t st200 = (o && o + 1 <= nx_mem_size) ? nx_ld8(c, o + 0x200) : 0xff;
        uint32_t cnt = nx_ld32(c, 0x3c9f400ull);  /* state-8 per-frame counter */
        uint64_t g = nx_ld64(c, 0x3cc6bb0ull);
        uint64_t s = nx_ld64(c, 0x3ca5490ull);
        uint64_t g40 = (g && g + 0x48 <= nx_mem_size) ? nx_ld64(c, g + 0x40) : 0;
        char fl[64];
        int fn = 0;
        if (s && s + 0x23d8 <= nx_mem_size)
          for (int k = 0; k < 48; k++) {
            uint64_t p = s + 0x23d8 + 0x50ull * (unsigned)k;
            if (p >= nx_mem_size) break;
            fl[fn++] = (nx_ld8(c, p) & 2) ? '1' : '0';
          }
        fl[fn] = 0;
        fprintf(stderr, "[fl] tid=%u%s st200=%u cnt=%#x g=%#llx g38=%#x g3c=%#x g54=%#x "
                        "g60=%#llx g40=%#llx g40_130=%#x g40_10=%#x s=%#llx "
                        "fail=%#llx w0=%#llx x8=%#llx x19=%#llx nfail=%u flags=%s\n",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "", st200, cnt,
                (unsigned long long)g,
                (unsigned)(g && g + 0x38 < nx_mem_size ? nx_ld8(c, g + 0x38) : 0xff),
                (unsigned)(g && g + 0x3c < nx_mem_size ? nx_ld32(c, g + 0x3c) : 0xffffffffu),
                (unsigned)(g && g + 0x54 < nx_mem_size ? nx_ld32(c, g + 0x54) : 0xffffffffu),
                (unsigned long long)(g ? nx_ld64(c, g + 0x60) : 0),
                (unsigned long long)g40,
                (unsigned)(g40 && g40 + 0x134 <= nx_mem_size ? nx_ld32(c, g40 + 0x130) : 0xffffffffu),
                (unsigned)(g40 && g40 + 0x14 <= nx_mem_size ? nx_ld32(c, g40 + 0x10) : 0xffffffffu),
                (unsigned long long)s,
                (unsigned long long)nx_flow_fail_pc, (unsigned long long)nx_flow_fail_w0,
                (unsigned long long)nx_flow_fail_x8, (unsigned long long)nx_flow_fail_x19,
                nx_flow_fail_n, fl);
        {
          extern uint64_t nx_w_dyn;
          uint64_t tbo = nx_ld64(c, 0x3cc4a40ull);
          if (tbo && !nx_w_dyn) { nx_w_dyn = tbo; fprintf(stderr, "[dw] watch base=%#llx\n", (unsigned long long)tbo); }
          { extern uint64_t nx_w_scene;
            if (o && !nx_w_scene) { nx_w_scene = o;
              fprintf(stderr, "[dw] scene watch=%#llx\n", (unsigned long long)o); } }
          uint64_t tbv = nx_ld64(c, 0x3cc4b28ull);
          uint32_t nlen = nx_ld32(c, 0x3ccf620ull);
          uint64_t nptr = nx_ld64(c, 0x3ccf628ull);
          char nm[17] = {0};
          if (nptr && nptr + 17 <= nx_mem_size)
            for (int i = 0; i < 16; i++) {
              uint8_t ch = nx_ld8(c, nptr + i);
              nm[i] = (ch >= 0x20 && ch < 0x7f) ? (char)ch : '.';
            }
          uint64_t ob0 = tbo ? nx_ld64(c, tbo + 0xb0) : 0;
          uint64_t ob8 = tbo ? nx_ld64(c, tbo + 0xb8) : 0;
          uint64_t stp = o ? nx_ld64(c, o + 0x540) : 0;
          char stpn[17] = {0};
          if (stp && stp + 17 <= nx_mem_size)
            for (int i = 0; i < 16; i++) {
              uint8_t ch = nx_ld8(c, stp + i);
              stpn[i] = (ch >= 0x20 && ch < 0x7f) ? (char)ch : (ch ? '?' : 0);
              if (!ch) break;
            }
          fprintf(stderr, "[tb] step=%s obj=%#llx ver=%#x tile=%#llx b60=%#x b0=%#llx b8=%#llx"
                  " s420=%u s424=%u s42c=%u s42d=%u s8c9=%u b40b=%u b40c=%u g1=%#llx g2=%#llx d40=%#x"
                  " fo=%llu fr=%llu fb=%llu name_len=%u name=\"%s\"\n",
                  stpn, (unsigned long long)tbo,
                  (unsigned)(tbo && tbo + 0xd4 <= nx_mem_size ? nx_ld32(c, tbo + 0xd0) : 0xffffffffu),
                  (unsigned long long)tbv,
                  (unsigned)(tbo && tbo + 0x61 <= nx_mem_size ? nx_ld8(c, tbo + 0x60) : 0xff),
                  (unsigned long long)ob0, (unsigned long long)ob8,
                  (unsigned)nx_ld32(c, 0x3c9f420ull), (unsigned)nx_ld32(c, 0x3c9f424ull),
                  (unsigned)nx_ld32(c, 0x3c9f42cull), (unsigned)nx_ld32(c, 0x3c9f42dull),
                  (unsigned)(o && o + 0x8ca <= nx_mem_size ? nx_ld8(c, o + 0x8c9) : 0xff),
                  (unsigned)nx_ld8(c, 0x3c9f40bull), (unsigned)nx_ld8(c, 0x3c9f40cull),
                  (unsigned long long)nx_ld64(c, 0x3c9fd78ull),
                  (unsigned long long)nx_ld64(c, 0x3d1fd78ull),
                  (unsigned)(nx_ld64(c, 0x3c9f320ull) &&
                             nx_ld64(c, 0x3c9f320ull) + 0x8d0 <= nx_mem_size &&
                             nx_ld64(c, nx_ld64(c, 0x3c9f320ull) + 0x8d0) &&
                             nx_ld64(c, nx_ld64(c, 0x3c9f320ull) + 0x8d0) + 0x44 <= nx_mem_size
                             ? nx_ld32(c, nx_ld64(c, nx_ld64(c, 0x3c9f320ull) + 0x8d0) + 0x40)
                             : 0xffffffffu),
                  (unsigned long long)({ extern uint64_t nx_fs_opens; nx_fs_opens; }),
                  (unsigned long long)({ extern uint64_t nx_fs_reads; nx_fs_reads; }),
                  (unsigned long long)({ extern uint64_t nx_fs_bytes; nx_fs_bytes; }),
                  nlen, nm);
          { static uint32_t lastd = 0xffffffffu;
            extern uint64_t nx_w_d8;
            uint64_t scx = nx_ld64(c, 0x3c9f320ull);
            uint64_t d8x = (scx && scx + 0x8d8 <= nx_mem_size) ? nx_ld64(c, scx + 0x8d0) : 0;
            { extern int nx_req_seen, nx_exp4_n;
              if (nx_experiments_on == 1 && nx_req_seen && d8x) {
                static unsigned n4;
                if (++n4 == 30) {
                  uint64_t sc2 = nx_ld64(c, 0x3c9f320ull);
                  uint64_t o2 = (sc2 && sc2 + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc2 + 0x8d0) : 0;
                  if (o2 && o2 + 0x44 <= nx_mem_size && nx_ld32(c, o2 + 0x40) == 3) {
                    nx_st32(c, o2 + 0x40, 6);
                    nx_exp4_n++;
                    fprintf(stderr, "[hack4] simulate load complete: d800+0x40 3->6 obj=%#llx\n",
                            (unsigned long long)o2);
                  }
                }
              } }
            { uint64_t sc3 = nx_ld64(c, 0x3c9f320ull);
              uint64_t o3 = (sc3 && sc3 + 0x8d8 <= nx_mem_size) ? nx_ld64(c, sc3 + 0x8d0) : 0;
              uint32_t dv = (o3 && o3 + 0x44 <= nx_mem_size) ? nx_ld32(c, o3 + 0x40) : 0xffffffffu;
              if (dv != lastd) {
                uint32_t od = lastd;
                lastd = dv;
                fprintf(stderr, "[d40x] d800+0x40 %#x -> %#x state=%#x\n",
                        od, dv, nx_ld32(c, 0x3c9f420ull));
              } }
            if (d8x && !nx_w_d8 && d8x + 0x90 <= nx_mem_size) {
              nx_w_d8 = d8x;
              uint64_t vt = nx_ld64(c, d8x);
              fprintf(stderr, "[d8] early watch=%#llx vt=%#llx m28=%#llx\n",
                      (unsigned long long)d8x, (unsigned long long)vt,
                      (unsigned long long)(vt && vt + 0x30 <= nx_mem_size ? nx_ld64(c, vt + 0x28) : 0));
            } }
        }
        uint64_t lc = nx_ld64(c, 0x3ce0b58ull);
        if (lc && lc + 0xe0 <= nx_mem_size) {
          char lcn[33];
          int k = 0;
          while (k < 32) {
            uint8_t ch = nx_ld8(c, lc + 0xc0 + (uint64_t)k);
            if (!ch || ch < 0x20 || ch > 0x7e) break;
            lcn[k++] = (char)ch;
          }
          lcn[k] = 0;
          fprintf(stderr, "[lc] lc=%#llx name=\"%s\" a0=%#llx st30=%#x b08=%#x b10=%#x "
                          "b24=%#x st130=%#x\n",
                  (unsigned long long)lc, lcn, (unsigned long long)nx_ld64(c, lc + 0xa0),
                  (unsigned)nx_ld32(c, lc + 0x30), (unsigned)nx_ld8(c, lc + 0x08),
                  (unsigned)nx_ld32(c, lc + 0x10), (unsigned)nx_ld32(c, lc + 0x24),
                  (unsigned)nx_ld32(c, lc + 0x130));
        }
        { /* TEMP DEBUG: app step machine + GameScene step name. */
          uint64_t sc = nx_app_scene;
          uint64_t step = (sc && sc + 0x730 <= nx_mem_size) ? nx_ld64(c, sc + 0x728) : 0;
          char hex[2 * 32 + 1] = {0}, asc[33] = {0};
          int n = 0;
          if (step && step + 32 <= nx_mem_size)
            for (int i = 0; i < 32; i++) {
              uint8_t b = nx_ld8(c, step + (uint64_t)i);
              snprintf(hex + 2 * i, 3, "%02x", b);
              asc[i] = (b >= 0x20 && b < 0x7f) ? (char)b : '.';
              if (!b) n = i;
            }
          asc[32] = 0;
          if (step && n) asc[n] = 0;
          uint64_t sm = nx_ld64(c, 0x3ca49b8ull);
          fprintf(stderr, "[ap] sc=%#llx a0=%#llx a8=%#llx e0=%#llx d0=%#llx 1e8=%#llx "
                          "step=%#llx asc=\"%s\" appstate=%#x seq=%#x b330=%u b348=%u "
                          "b370=%u c14=%#x c18=%#x c29=%u sm=%#llx sm29=%u sm2b=%u sm498=%#x "
                          "appcnt=%lu seqcnt=%lu gate=%lu b0=%lu b1=%lu "
                          "gin=%lu l1=%lu l2=%lu lcb=%lu gsm=%#llx gsc=%#llx l1a=%#llx l2a=%#llx "
                          "evt=%lu evtw0=%#llx evtw1=%#llx nsc=%lu alr=%#llx aobj=%#llx slr=%#llx "
                          "wvt=%#llx wsub=%#llx\n",
                  (unsigned long long)sc,
                  (unsigned long long)(sc ? nx_ld64(c, sc + 0x2a0) : 0),
                  (unsigned long long)(sc ? nx_ld64(c, sc + 0x2a8) : 0),
                  (unsigned long long)(sc ? nx_ld64(c, sc + 0x1e0) : 0),
                  (unsigned long long)(sc ? nx_ld64(c, sc + 0x1d0) : 0),
                  (unsigned long long)(sc ? nx_ld64(c, sc + 0x1e8) : 0),
                  (unsigned long long)step, asc,
                  (unsigned)nx_ld32(c, 0x3c9f328ull), (unsigned)nx_ld32(c, 0x3c9f32cull),
                  (unsigned)nx_ld8(c, 0x3c9f330ull), (unsigned)nx_ld8(c, 0x3c9f348ull),
                  (unsigned)nx_ld8(c, 0x3c9f370ull),
                  (unsigned)nx_ld32(c, 0x3ccfc14ull), (unsigned)nx_ld32(c, 0x3ccfc18ull),
                  (unsigned)nx_ld8(c, 0x3ccfc29ull),
                  (unsigned long long)sm,
                  (unsigned)(sm ? nx_ld8(c, sm + 0x29) : 0xff),
                  (unsigned)(sm ? nx_ld8(c, sm + 0x2b) : 0xff),
                  (unsigned)nx_ld32(c, 0x3ca5498ull),
                  nx_app_calls, nx_seq_calls, nx_gate_hits, nx_gate_2b0, nx_gate_2b1,
                  nx_gate_in, nx_latch1, nx_latch2, nx_latch_cb,
                  (unsigned long long)nx_gate_sm, (unsigned long long)nx_gate_scene,
                  (unsigned long long)nx_l1a, (unsigned long long)nx_l2a,
                  nx_evt_calls, (unsigned long long)nx_evt_w0, (unsigned long long)nx_evt_w1,
                  nx_sc_calls, (unsigned long long)nx_app_lr, (unsigned long long)nx_app_obj,
                  (unsigned long long)nx_seq_lr, (unsigned long long)nx_wrap_vt,
                  (unsigned long long)nx_wrap_sub);
        }
      }
    }
    if (a == 0x1df4eb0ull) {
      static unsigned gsn;
      if (gsn++ < 8)
        fprintf(stderr, "[gs] tid=%u%s arg=%#llx lr=%#llx\n",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "",
                (unsigned long long)c->x[0], (unsigned long long)c->x[30]);
    }
    if (a == 0x2a35860ull || a == 0x2a25370ull) {
      /* TEMP DEBUG: scene resource bind/unbind by scene id ([obj+0xc0]).
         Id 1 binds the "Title" resource, 0x5a/0x5b bind "BootUp". */
      static uint32_t seen[96];
      static unsigned sn;
      uint64_t o = c->x[0];
      uint32_t id = (o && o + 0xc4 <= nx_mem_size) ? nx_ld32(c, o + 0xc0) : 0xffffffffu;
      uint32_t key = (id << 1) | (a == 0x2a35860ull ? 0u : 1u);
      int dup = 0;
      for (unsigned k = 0; k < sn; k++) if (seen[k] == key) { dup = 1; break; }
      if (!dup && sn < 96) {
        seen[sn++] = key;
        fprintf(stderr, "[sc] %s id=%#x obj=%#llx lr=%#llx tid=%u%s\n",
                a == 0x2a35860ull ? "bind" : "unbind", id,
                (unsigned long long)o, (unsigned long long)c->x[30], nx_host_tid(),
                nx_is_boot_thread() ? "M" : "");
      }
    }
    if (a == 0x23a03d0ull && nx_read_counter() - last_jm > 19200000ull) {
      last_jm = nx_read_counter();
      uint64_t m = c->x[0];
      int n = 0;
      uint64_t arr = 0;
      if (m && m + 0xb8 <= nx_mem_size) {
        n = (int)(int32_t)nx_ld32(c, m + 0x78);
        arr = nx_ld64(c, m + 0x80);
      }
      fprintf(stderr, "[jm] tid=%u%s enter mgr=%#llx vt=%#llx n=%d arr=%#llx flag9c=%u "
                      "flag98=%u lr=%#llx\n",
              nx_host_tid(), nx_is_boot_thread() ? "M" : "",
              (unsigned long long)m, (unsigned long long)(m ? nx_ld64(c, m) : 0), n,
              (unsigned long long)arr, (unsigned)(m ? nx_ld8(c, m + 0x9c) : 0),
              (unsigned)(m ? nx_ld32(c, m + 0x98) : 0),
              (unsigned long long)c->x[30]);
      if (arr && n > 0 && n < 64)
        for (int i = 0; i < n && i < 6; i++) {
          uint64_t e = nx_ld64(c, arr + 8ull * (unsigned)i);
          if (!e || e + 0x178 > nx_mem_size) continue;
          fprintf(stderr, "[jm]  j%d=%#llx vt=%#llx id=%#x st4=%#x st100=%#x r0=%#x "
                          "rf8=%#x ev170=%#x ev38=%#x hnd=%#llx\n",
                  i, (unsigned long long)e, (unsigned long long)nx_ld64(c, e),
                  (unsigned)nx_ld32(c, e + 0xfc), (unsigned)nx_ld32(c, e + 0xd4),
                  (unsigned)nx_ld32(c, e + 0x100), (unsigned)nx_ld32(c, e + 0xd0),
                  (unsigned)nx_ld32(c, e + 0xf8), (unsigned)nx_ld32(c, e + 0x170),
                  (unsigned)nx_ld32(c, e + 0x38), (unsigned long long)nx_ld64(c, e + 0xe0));
        }
    }
    if (a == 0x2a2b81cull) {
      static unsigned tn2;
      if (tn2++ < 8)
        fprintf(stderr, "[tz] tid=%u%s unit=%#llx lr=%#llx\n",
                nx_host_tid(), nx_is_boot_thread() ? "M" : "",
                (unsigned long long)c->x[19], (unsigned long long)c->x[30]);
    }
  }
  static Ov sorted[sizeof ovs / sizeof ovs[0]];
  static int ready;
  unsigned n = (unsigned)(sizeof ovs / sizeof ovs[0]);
  if (!ready) {
    memcpy(sorted, ovs, sizeof ovs);
    qsort(sorted, n, sizeof sorted[0], ov_cmp);
    ready = 1;
  }
  unsigned lo = 0, hi = n;
  while (lo < hi) {
    unsigned m = (lo + hi) / 2;
    if (sorted[m].a < a) lo = m + 1;
    else if (sorted[m].a > a) hi = m;
    else {
      /* TEMP DEBUG: first use of each HLE override, so the title-phase stubs
         (applet/oe/...) can be attributed without instrumenting each one. */
      static uint64_t seen[160];
      static unsigned seen_n;
      int hit = 0;
      for (unsigned k = 0; k < seen_n; k++) if (seen[k] == a) { hit = 1; break; }
      if (!hit && seen_n < 160) {
        seen[seen_n++] = a;
        fprintf(stderr, "[ov] a=%#llx tid=%u lr=%#llx\n",
                (unsigned long long)a, nx_host_tid(), (unsigned long long)c->x[30]);
      }
      sorted[m].f(c); return 1;
    }
  }
  return nx_nvn_call(c, a);
}

int nx_experiments_on;   /* TEMP DEBUG: enables the loader-gate experiments (?exp=1) */
int nx_req_seen;
int nx_exp4_n;
__attribute__((used)) void nx_set_experiments(int on) { nx_experiments_on = on; }
