// wasm boot entry: guest memory, loader, SVC/HLE stubs, entry into nn::init::Start.
#include "cpu.h"
#include "loader.h"
#include "ipc.h"
#include "romfs.h"
#include "guest_layout.h"
#include "thread_core.h"
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

/* SDK TLS slots are host-side; page reuse must reset both representations
   before the new owner executes any guest code. Implemented by overrides.c. */
extern void nx_tls_reset(uint64_t base);

static Ctx g;
static char g_status[4096];
/* Boot thread identity, used by the wait tracing (defined near boot_thread). */
static pthread_t g_boot_pt;
static volatile int g_boot_pt_set;

/* Guest layout (see docs/botw-1.6.0.md). Modules, thread stacks and the heap are
   identity-mapped; the alias region is page-table backed (nx_alias_map) and is
   what MapPhysicalMemory commits for VAMM/physical-memory heaps. The SDK's
   stack allocator takes its range from svcGetInfo(14/15), so that range is kept
   clear of the module image, the main stack and the TLS page. */
/* Physical backing for alias-region pages lives in the unused tail of the arena. */
#define GUEST_ALIAS_SCRATCH GUEST_HEAP_END

#define MAX_STACK_MAPS 256
typedef struct { uint64_t dst, src, size; } StackMap;
static StackMap g_stack_maps[MAX_STACK_MAPS];
static unsigned g_stack_map_count;
/* overrides.c: hand a freed alias-stack range back to AddressSpaceAllocator. */
void nx_free_space(uint64_t dst, uint64_t msize);
static uint8_t g_alias_committed[NX_ALIAS_SIZE >> 12];
static uint64_t g_alias_scratch_next;
static uint64_t g_heap_size;


/* Horizon counts *live* threads against the process limit; a thread that has
   exited stops counting even though its handle stays open until CloseHandle
   (the SDK keeps Thread objects alive and only joins them).  Model the two
   separately: a large handle table, and a cap on started-and-running threads.
   The on-console kernel reports OutOfResource (0xE000CE01) and nnSdk retries
   CreateThread a few times, so transient peaks do not abort the game.

   The guest joins short-lived threads in a steady stream (one per frame in the
   render task), but never closes their handles; a fixed table therefore fills
   with finished threads.  Recycle a slot once its thread has been joined: the
   handle is generation-tagged so a stale handle from a recycled slot reports
   "already signalled" instead of aliasing the new thread.

   The low 30 bits are reserved: nnSdk uses the thread handle as the owner tag
   of InternalCriticalSectionImplByHorizon, whose bit 30 is the "contended"
   flag (and is stripped before the owner comparison).  A handle with bit 30 set
   would look permanently contended and the SDK would spin in Enter() forever,
   so keep bit 31:30 clear. */
#define MAX_GT GUEST_THREAD_SLOTS
#define MAX_LIVE_GT 128
#define NX_RESULT_OUT_OF_RESOURCE 0xE000CE01ull
#define GT_HANDLE_TAG 0x10000000u
#define GT_HANDLE_CLASS 0xF0000000u
#define GT_INDEX_MASK 0x3FFu
#define GT_GEN_SHIFT 10
#define GT_GEN_MASK 0x3FFFFu
typedef struct {
  int used, started, finished, joined;
  uint32_t gen;
  pthread_t pt;
  uint64_t entry, arg, sp;
  /* Kernel affinity belongs to the thread, not to the host pthread's CPU. */
  NxCoreState core;
  /* TEMP DEBUG: current blocking wait of this guest thread (see svc_wait_key). */
  volatile uint32_t htid;
  volatile int waiting;
  volatile int64_t w_since_ms;
  volatile uint64_t w_cond, w_mutex;
  volatile uint32_t w_tag;
  Ctx ctx;
} GuestThread;
static GuestThread gthreads[MAX_GT];
/* TEMP DEBUG: map a running Ctx back to its thread slot (for wait diagnostics). */
static GuestThread *gt_ctx(Ctx *c) {
  for (int i = 0; i < MAX_GT; i++)
    if (gthreads[i].used && &gthreads[i].ctx == c) return &gthreads[i];
  return NULL;
}
static int64_t nx_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int gt_lookup(uint32_t h) {
  if ((h & GT_HANDLE_CLASS) != GT_HANDLE_TAG) return -1;
  unsigned i = h & GT_INDEX_MASK;
  uint32_t gen = (h >> GT_GEN_SHIFT) & GT_GEN_MASK;
  if (i >= MAX_GT || !gthreads[i].used || gthreads[i].gen != gen) return -1;
  return (int)i;
}
/* Core state is shared with parent-driven SetThreadCoreMask calls.
   Handle one denotes the SDK boot thread; pseudo-current is resolved via Ctx. */
#define NX_CORE_CURRENT_HANDLE 0xFFFF8000u
#define NX_CORE_BAD_HANDLE 0xE401u
static pthread_mutex_t g_core_lock = PTHREAD_MUTEX_INITIALIZER;
/* Boot has no recyclable worker slot and starts pinned to process core zero.
   This is virtual affinity; browser/host CPU placement remains unrelated. */
static NxCoreState g_boot_core = {.ideal = 0, .current = 0, .mask = 1};
static NxCoreState *thread_core_locked(Ctx *c, uint32_t handle) {
  /* The SDK boot handle is distinct from generation-tagged worker handles.
     Resolve it before consulting the recyclable worker table. */
  if (handle == 1) return &g_boot_core;
  if (handle == NX_CORE_CURRENT_HANDLE) {
    if (c == &g) return &g_boot_core;
    GuestThread *t = gt_ctx(c);
    return t ? &t->core : NULL;
  }
  /* Retain generation validation so a stale handle cannot change the core
     of a new worker that reused the old thread-table reservation. */
  int i = gt_lookup(handle);
  return i >= 0 ? &gthreads[i].core : NULL;
}
/* Build output registers from a single snapshot while affinity is locked.
   On a bad handle, leave the caller's output storage untouched. */
static uint32_t thread_core_get(Ctx *c, uint32_t handle, NxCoreState *out) {
  pthread_mutex_lock(&g_core_lock);
  NxCoreState *state = thread_core_locked(c, handle);
  if (state) *out = *state;
  pthread_mutex_unlock(&g_core_lock);
  return state ? 0 : NX_CORE_BAD_HANDLE;
}
/* Parent threads can retarget a worker, so policy validation and assignment
   share one lock. The policy preserves all fields when a request is invalid. */
static uint32_t thread_core_set(Ctx *c, uint32_t handle, int32_t ideal, uint64_t mask) {
  NxCoreState next = {0};
  pthread_mutex_lock(&g_core_lock);
  NxCoreState *state = thread_core_locked(c, handle);
  uint32_t result = state ? nx_core_set(state, ideal, mask) : NX_CORE_BAD_HANDLE;
  if (state) next = *state;
  pthread_mutex_unlock(&g_core_lock);
  /* Mask updates are infrequent; keep a bounded record of real requests.
     Log after unlocking so diagnostics cannot hold up affinity readers. */
  static unsigned reported;
  if (__atomic_fetch_add(&reported, 1, __ATOMIC_RELAXED) < 64)
    fprintf(stderr, "[core] set handle=%#x requested_i32=%d mask_u64=%#llx current_i32=%d result=%#x tid=%u\n",
            handle, ideal, (unsigned long long)mask, next.current, result, nx_host_tid());
  return result;
}
/* Boot runs on its own host thread; the dispatch code identifies it so
   diagnostics can distinguish the main guest thread from workers. */
static pthread_t g_boot_pt;
static volatile int g_boot_pt_set;
static volatile int g_boot_done;

uint32_t nx_host_tid(void) {
  static uint32_t next;
  static __thread int32_t my;
  if (!my) my = (int32_t)(__atomic_fetch_add(&next, 1u, __ATOMIC_RELAXED) + 1);
  return (uint32_t)my;
}
int nx_is_boot_thread(void) {
  return g_boot_pt_set && pthread_equal(pthread_self(), g_boot_pt);
}

/* TEMP DEBUG: a small ring of the most recent synchronization syscalls.  When a
   guest parse trips over a buffer another thread is filling, the ring shows
   exactly which waits/signals preceded it, without needing per-call logging. */
typedef struct { uint32_t imm, tid, boot; uint64_t a, b, c, pc; } SyncRec;
#define NX_SYNC_RING 4096
static SyncRec g_sync_ring[NX_SYNC_RING];
static unsigned g_sync_pos;
volatile int nx_stall_trace;   /* TEMP DEBUG: enabled by the watchdog at a loader stall */
volatile int nx_exp6_done;     /* TEMP DEBUG: ?exp=1 forced load-complete experiment */
volatile uint64_t nx_boot_wait_addr;
volatile uint32_t nx_boot_wait_word;
void nx_sync_rec(uint32_t imm, uint64_t a, uint64_t b, uint64_t c, uint64_t pc) {
  unsigned i = __atomic_fetch_add(&g_sync_pos, 1u, __ATOMIC_RELAXED);
  SyncRec *r = &g_sync_ring[i & (NX_SYNC_RING - 1)];
  r->imm = imm; r->tid = nx_host_tid(); r->boot = (uint32_t)nx_is_boot_thread();
  r->a = a; r->b = b; r->c = c; r->pc = pc;
}
void nx_dump_boot_ring(void) {
  unsigned pos = __atomic_load_n(&g_sync_pos, __ATOMIC_RELAXED);
  unsigned start = pos > NX_SYNC_RING ? pos - NX_SYNC_RING : 0;
  fprintf(stderr, "[bring] boot-thread sync records (window %u..%u):\n", start, pos);
  for (unsigned i = start; i < pos; i++) {
    SyncRec *r = &g_sync_ring[i & (NX_SYNC_RING - 1)];
    if (!r->boot) continue;
    fprintf(stderr, "[bring] %u svc=%#x a=%#llx b=%#llx c=%#llx pc=%#llx\n",
            i, r->imm, (unsigned long long)r->a,
            (unsigned long long)r->b, (unsigned long long)r->c,
            (unsigned long long)r->pc);
  }
}
void nx_dump_sync_ring(void) {  unsigned pos = __atomic_load_n(&g_sync_pos, __ATOMIC_RELAXED);
  unsigned start = pos > NX_SYNC_RING ? pos - NX_SYNC_RING : 0;
  fprintf(stderr, "[ring] %u records pos=%u tid=%u\n", pos - start, pos, nx_host_tid());
  for (unsigned i = start; i < pos; i++) {
    SyncRec *r = &g_sync_ring[i & (NX_SYNC_RING - 1)];
    fprintf(stderr, "[ring] %u svc=%#x tid=%u a=%#llx b=%#llx c=%#llx pc=%#llx\n",
            i, r->imm, r->tid, (unsigned long long)r->a,
            (unsigned long long)r->b, (unsigned long long)r->c,
            (unsigned long long)r->pc);
  }
}

static void *guest_thread_main(void *p) {
  GuestThread *t = p;
  memset(&t->ctx, 0, sizeof t->ctx);
  t->ctx.sp = t->sp & ~0xFull;
  t->ctx.x[0] = t->arg;
  uint64_t tls = nx_guest_tls_reset(nx_mem, nx_mem_size, (unsigned)(t - gthreads) + 1);
  if (!tls) nx_fault(GUEST_TLS, GUEST_TLS_PAGE_SIZE, t->entry, "TLS reservation");
  t->ctx.tpidr_el0 = tls;
  t->ctx.tpidrro_el0 = tls;
  nx_tls_reset(tls);
  t->htid = nx_host_tid();
  fprintf(stderr, "[gt] start tid=%u entry=%#llx sp=%#llx arg=%#llx tls=%#llx\n",
          nx_host_tid(), (unsigned long long)t->entry, (unsigned long long)t->sp,
          (unsigned long long)t->arg, (unsigned long long)tls);
  t->ctx.nx_next = t->entry; nx_dispatch(&t->ctx);
  fprintf(stderr, "[gt] thread returned entry=%#llx\n", (unsigned long long)t->entry);
  t->finished = 1;
  return NULL;
}

static int thread_create(uint64_t entry, uint64_t arg, uint64_t sp, const NxCoreState *core) {
  sp &= ~0xFull;  /* Horizon aligns the initial SP down from the supplied stack top */
  { /* TEMP DEBUG: guest thread table occupancy (leaks exhaust MAX_GT). */
    static unsigned tc, tf;
    int used = 0, live = 0;
    for (int i = 0; i < MAX_GT; i++) {
      if (!gthreads[i].used) continue;
      used++;
      if (gthreads[i].started && !gthreads[i].finished) live++;
    }
    if (tc < 120) { tc++; fprintf(stderr, "[tc] create entry=%#llx sp=%#llx used=%d live=%d\n",
                                  (unsigned long long)entry, (unsigned long long)sp, used, live); }
    if ((used == MAX_GT || live >= MAX_LIVE_GT) && tf < 8) {
      tf++;
      fprintf(stderr, "[tc] EXHAUSTED entry=%#llx sp=%#llx used=%d live=%d\n",
              (unsigned long long)entry, (unsigned long long)sp, used, live);
    }
  }
  {
    int used = 0, live = 0;
    for (int i = 0; i < MAX_GT; i++) {
      if (!gthreads[i].used) continue;
      used++;
      if (gthreads[i].started && !gthreads[i].finished) live++;
    }
    if (used == MAX_GT || live >= MAX_LIVE_GT) return 0;
  }
  for (int i = 0; i < MAX_GT; i++) {
    if (!gthreads[i].used) {
      gthreads[i].used = 1; gthreads[i].started = 0; gthreads[i].finished = 0;
      gthreads[i].joined = 0;
      gthreads[i].gen = (gthreads[i].gen + 1) & GT_GEN_MASK;
      if (!gthreads[i].gen) gthreads[i].gen = 1;
      gthreads[i].entry = entry; gthreads[i].arg = arg; gthreads[i].sp = sp;
      /* Preserve the requested virtual core before the worker can start.
         Recycled reservations must not retain the previous owner's affinity.
         StartThread follows only after this handle is returned to the SDK. */
      pthread_mutex_lock(&g_core_lock);
      gthreads[i].core = *core;
      pthread_mutex_unlock(&g_core_lock);
      static unsigned core_created;
      if (__atomic_fetch_add(&core_created, 1, __ATOMIC_RELAXED) < 40)
        fprintf(stderr, "[core] create slot_u32=%u ideal_i32=%d mask_u64=%#llx tid=%u\n",
                (unsigned)i, core->ideal, (unsigned long long)core->mask, nx_host_tid());
      return (int)(GT_HANDLE_TAG | (gthreads[i].gen << GT_GEN_SHIFT) | (uint32_t)i);
    }
  }
  return 0;
}
static int thread_start(uint32_t h) {
  int i = gt_lookup(h);
  if (i < 0) {
    static unsigned sf;
    if (sf++ < 30)
      fprintf(stderr, "[ts] start FAIL h=%#x (no slot)\n", h);
    return -1;
  }
  { static unsigned ss;
    if (ss++ < 40)
      fprintf(stderr, "[ts] start h=%#x slot=%d entry=%#llx sp=%#llx\n",
              h, i, (unsigned long long)gthreads[i].entry,
              (unsigned long long)gthreads[i].sp); }
  if (gthreads[i].started) return 0;
  gthreads[i].started = 1;
  int rc = pthread_create(&gthreads[i].pt, NULL, guest_thread_main, &gthreads[i]);
  fprintf(stderr, "[gt] pthread_create h=%#x rc=%d entry=%#llx\n", h, rc,
          (unsigned long long)gthreads[i].entry);
  if (rc != 0) {
    /* Host refused the thread (worker/stack limits): release the slot so the
       guest can retry instead of pinning a dead handle. */
    gthreads[i].started = 0;
    gthreads[i].used = 0;
  }
  return rc;
}
static void thread_wait(uint32_t h) {
  int i = gt_lookup(h);
  if (i < 0 || !gthreads[i].started) return;
  /* A thread handle is signalled once the thread exits; the guest observes it
     through svcWaitSynchronizationN.  Join exactly once (guests also close the
     handle, which joins again) and never join ourselves.  Two guest threads
     may wait on the same handle, so claim the join atomically. */
  if (pthread_equal(pthread_self(), gthreads[i].pt)) return;
  { int expected = 0;
    if (!__atomic_compare_exchange_n(&gthreads[i].joined, &expected, 1, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      return; }
  { /* TEMP DEBUG: thread joins serialise guest work; show what we wait on. */
    static unsigned jl;
    if (jl++ < 200)
      fprintf(stderr, "[join] tid=%u h=%#x idx=%d finished=%d pc=%#llx\n",
              nx_host_tid(), h, i,
              gthreads[i].finished, (unsigned long long)gthreads[i].ctx.pc);
  }
  pthread_join(gthreads[i].pt, NULL);
  gthreads[i].joined = 1;
  gthreads[i].finished = 1;
  /* The guest never destroys its Thread objects, so reclaim the slot now that
     the thread is joinable-and-joined.  A later wait on this (now stale) handle
     still reports signalled: gt_lookup fails and the wait paths treat an
     unknown handle as already signalled. */
  gthreads[i].used = 0;
}
static void thread_close(uint32_t h) {
  int i = gt_lookup(h);
  if (i < 0) return;
  thread_wait(h);
  /* Release only once the join has actually completed (or the thread was never
     started); a concurrent waiter owns the slot until then. */
  if (!gthreads[i].started || gthreads[i].finished) {
    gthreads[i].used = 0;
    { /* TEMP DEBUG: closes are the only explicit way a slot is recycled. */
      static unsigned cl;
      if (cl++ < 200)
        fprintf(stderr, "[thc] tid=%u h=%#x idx=%d started=%d finished=%d\n",
                nx_host_tid(), h, i, gthreads[i].started, gthreads[i].finished);
    }
  }
}

void nx_cb_ready(Ctx *c) {
  nx_run_init_arrays_named(c, "sdk");
  nx_run_init_arrays_named(c, "subsdk0");
}
void nx_cb_inits(Ctx *c) { nx_run_init_arrays(c); }
void nx_cb_finis(Ctx *c) { nx_run_fini_arrays(c); }

Ctx *nx_cur_ctx;

/* Host implementation of CheckGuardSpace(allocator, dst, size, reserve): the
   guarded window around a new alias stack must not touch another mapping. */
int nx_stack_guard_ok(uint64_t dst, uint64_t size, uint64_t reserve) {
  if (size == 0 || dst < GUEST_STACK_REGION + reserve) return 0;
  if (dst + size + reserve > GUEST_STACK_REGION + GUEST_STACK_REGION_SIZE) return 0;
  for (unsigned i = 0; i < g_stack_map_count; i++) {
    StackMap *m = &g_stack_maps[i];
    if (m->dst == dst) continue; /* the fresh mapping itself (size may be unaligned) */
    if (dst - reserve < m->dst + m->size && m->dst < dst + size + reserve) return 0;
  }
  return 1;
}

/* Called by nx_tick when the instruction budget is exhausted: show where every
   guest thread was, so a stall can be attributed. */
void nx_dump_threads(void) {
  fprintf(stderr, "[gt] main pc=%#llx lr=%#llx sp=%#llx x0=%#llx\n",
          (unsigned long long)g.pc, (unsigned long long)g.x[30],
          (unsigned long long)g.sp, (unsigned long long)g.x[0]);
  for (int i = 0; i < MAX_GT; i++)
    if (gthreads[i].used)
      {
        uint64_t wc = gthreads[i].w_cond;
        uint32_t ww = 0;
        if (gthreads[i].waiting && wc && wc + 4 <= nx_mem_size)
          ww = *(volatile uint32_t *)(nx_mem + nx_g2p(wc, 4, 0));
        fprintf(stderr, "[gt] thread %d tid=%u started=%d finished=%d pc=%#llx lr=%#llx sp=%#llx x0=%#llx entry=%#llx arg=%#llx wait=%d cond=%#llx mutex=%#llx tag=%#x wms=%lld word=%#x\n",
                i, (unsigned)gthreads[i].htid, gthreads[i].started, gthreads[i].finished,
                (unsigned long long)gthreads[i].ctx.pc, (unsigned long long)gthreads[i].ctx.x[30],
                (unsigned long long)gthreads[i].ctx.sp,
                (unsigned long long)gthreads[i].ctx.x[0], (unsigned long long)gthreads[i].entry,
                (unsigned long long)gthreads[i].arg,
                gthreads[i].waiting,
                (unsigned long long)gthreads[i].w_cond, (unsigned long long)gthreads[i].w_mutex,
                (unsigned)gthreads[i].w_tag,
                (long long)(gthreads[i].waiting ? nx_now_ms() - gthreads[i].w_since_ms : 0),
                ww);
        if (gthreads[i].ctx.pc >= 0x29ec600ull && gthreads[i].ctx.pc < 0x29eca00ull)
          fprintf(stderr, "[cp] th=%d pc=%#llx x8=%#llx x16=%#llx x17=%#llx x0=%#llx x4=%#llx\n",
                  i, (unsigned long long)gthreads[i].ctx.pc,
                  (unsigned long long)gthreads[i].ctx.x[8],
                  (unsigned long long)gthreads[i].ctx.x[16],
                  (unsigned long long)gthreads[i].ctx.x[17],
                  (unsigned long long)gthreads[i].ctx.x[0],
                  (unsigned long long)gthreads[i].ctx.x[4]);
      }
}

/* TEMP DEBUG: coarse guest call chain from a thread's saved sp. */
static void nx_dump_stack_of(const char *tag, uint64_t sp) {
  fprintf(stderr, "[bt] %s sp=%#llx:", tag, (unsigned long long)sp);
  int n = 0;
  for (uint64_t a = sp; a + 8 <= nx_mem_size && a < sp + 0x300 && n < 12; a += 8) {
    uint64_t v = *(uint64_t *)(nx_mem + a);
    if ((v >= 0x01000000ull && v < 0x03000000ull) ||
        (v >= 0x04000000ull && v < 0x04700000ull) ||
        (v >= 0x05000000ull && v < 0x05700000ull)) {
      fprintf(stderr, " %#llx", (unsigned long long)v);
      n++;
    }
  }
  fputc('\n', stderr);
}

/* ---------- process-wide keys (futex-style guest synchronization) ----------
   Horizon implements critical sections/condvars with svcArbitrateLock and
   svcWaitProcessWideKeyAtomic. Map every key address onto a host mutex+cond so
   waiting guest threads block instead of spinning. */
#define NX_FUTEX_SLOTS 512
typedef struct { pthread_mutex_t m; pthread_cond_t c; uint64_t gen; } NxFutex;
static NxFutex g_futex[NX_FUTEX_SLOTS];
static pthread_once_t g_futex_once = PTHREAD_ONCE_INIT;
static void futex_init(void) {
  for (int i = 0; i < NX_FUTEX_SLOTS; i++) {
    pthread_mutex_init(&g_futex[i].m, NULL);
    pthread_cond_init(&g_futex[i].c, NULL);
  }
}
static NxFutex *futex_for(uint64_t addr) {
  pthread_once(&g_futex_once, futex_init);
  return &g_futex[((addr >> 2) * 2654435761u) % NX_FUTEX_SLOTS];
}

static uint32_t *guest_u32(Ctx *c, uint64_t addr) {
  return (uint32_t *)(nx_mem + nx_g2p(addr, 4, c->pc));
}

/* Wait until *m == tag, re-acquiring the user lock. */
static void lock_reacquire(Ctx *c, uint64_t lock_addr, uint32_t tag) {
  uint32_t *w = guest_u32(c, lock_addr);
  if (tag == 0) return;
  for (;;) {
    uint32_t v = __atomic_load_n(w, __ATOMIC_ACQUIRE);
    if (v == 0) {
      uint32_t expected = 0;
      if (__atomic_compare_exchange_n(w, &expected, tag, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
      continue;
    }
    NxFutex *f = futex_for(lock_addr);
    pthread_mutex_lock(&f->m);
    if (__atomic_load_n(w, __ATOMIC_ACQUIRE) != 0) {
      struct timespec ts;
      clock_gettime(CLOCK_REALTIME, &ts);
      ts.tv_nsec += 1000000; /* 1 ms: no absolute deadlock during bring-up */
      if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
      pthread_cond_timedwait(&f->c, &f->m, &ts);
    }
    pthread_mutex_unlock(&f->m);
  }
}

static void svc_arbitrate_lock(Ctx *c, uint64_t lock_addr, uint32_t tag) {
  /* Horizon's kernel returns immediately when the mutex is already owned by
     the calling thread (bit 30 is the "contended" flag, not part of the owner
     tag).  nnSdk's InternalCriticalSectionImplByHorizon relies on this for
     re-entrant Enter() calls; without it the guest deadlocks against itself. */
  uint32_t *w = guest_u32(c, lock_addr);
  if ((__atomic_load_n(w, __ATOMIC_ACQUIRE) & 0xbfffffffu) == tag) return;
  lock_reacquire(c, lock_addr, tag);
}

static void svc_arbitrate_unlock(Ctx *c, uint64_t lock_addr) {
  uint32_t *w = guest_u32(c, lock_addr);
  __atomic_store_n(w, 0, __ATOMIC_RELEASE);
  NxFutex *f = futex_for(lock_addr);
  pthread_mutex_lock(&f->m);
  pthread_cond_broadcast(&f->c);
  pthread_mutex_unlock(&f->m);
}

/* WaitProcessWideKeyAtomic, following Horizon's protocol: the tag is published
   into the condition word, the guest mutex is released atomically with
   enqueueing on the condition variable, and the waiter only reports success
   when a signal actually arrived (tracked with a per-key generation counter, so
   a polling slice can never masquerade as a wakeup).  An expired timeout
   reports the kernel Timeout result, 0xea01, which is what the SDK's wait
   helper expects. */
#define NX_RESULT_TIMEOUT 0xea01u
#define NX_RESULT_INVALID_STATE 0xfa01u

/* TEMP DEBUG: walk the guest frame-pointer chain from a blocked Ctx so the
   call site that led into a long wait is visible. */
static void nx_dump_guest_frames(Ctx *c, const char *tag) {
  uint64_t fp = c->x[29];
  for (int i = 0; i < 10; i++) {
    if (fp < 0x1000000ull || fp + 16 > nx_mem_size) break;
    uint64_t prev = nx_ld64(c, fp);
    uint64_t ret = nx_ld64(c, fp + 8);
    if (ret < 0x1000000ull) break;
    fprintf(stderr, "[%s] f%d fp=%#llx ret=%#llx\n", tag, i,
            (unsigned long long)fp, (unsigned long long)ret);
    if (prev <= fp) break;
    fp = prev;
  }
}

static uint32_t svc_wait_key(Ctx *c, uint64_t mutex_addr, uint64_t cond_addr,
                             uint32_t tag, uint64_t timeout) {
  NxFutex *f = futex_for(cond_addr);
  GuestThread *me = gt_ctx(c);
  if (me) {
    me->w_cond = cond_addr; me->w_mutex = mutex_addr; me->w_tag = tag;
    me->w_since_ms = nx_now_ms(); me->waiting = 1;
  }
  pthread_mutex_lock(&f->m);
  /* Snapshot while the guest mutex is still held, so a signaller that has
     already completed its predicate update cannot have its signal lost. */
  uint64_t gen = f->gen;
  if (mutex_addr) {
    uint32_t *m = guest_u32(c, mutex_addr);
    /* The owner tag may carry the contended bit (0x40000000); Horizon releases
       the mutex if the owner is this waiter. */
    if ((__atomic_load_n(m, __ATOMIC_ACQUIRE) & ~0x40000000u) == tag)
      __atomic_store_n(m, 0, __ATOMIC_RELEASE);
  }
  {
    uint32_t *cv = cond_addr ? guest_u32(c, cond_addr) : NULL;
    if (cv) __atomic_store_n(cv, tag, __ATOMIC_RELEASE);
  }
  uint32_t result = NX_RESULT_TIMEOUT;
  int infinite = (timeout == ~0ull);
  struct timespec deadline;
  clock_gettime(CLOCK_REALTIME, &deadline);
  if (!infinite) {
    deadline.tv_sec += (time_t)(timeout / 1000000000ull);
    deadline.tv_nsec += (long)(timeout % 1000000000ull);
    if (deadline.tv_nsec >= 1000000000L) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000L; }
  }
  /* Infinite waits really are infinite: the SDK passes -1 whenever a timeout
     is impossible, and a timeout result then makes it treat the wait as a
     fatal error (nn::os asserts and calls Abort with 0xea01).  Idle worker
     threads legitimately sleep here for the rest of the process, so the wait
     is serviced in slices only to keep a stall diagnostic; it never gives up. */
  uint64_t waited_ns = 0;
  for (;;) {
    if (f->gen != gen) { result = 0; break; }
    struct timespec slice;
    if (infinite) {
      clock_gettime(CLOCK_REALTIME, &slice);
      slice.tv_nsec += 200000000L;
      if (slice.tv_nsec >= 1000000000L) { slice.tv_sec++; slice.tv_nsec -= 1000000000L; }
    } else {
      struct timespec now;
      clock_gettime(CLOCK_REALTIME, &now);
      if (now.tv_sec > deadline.tv_sec ||
          (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec)) break;
      slice = deadline;
    }
    struct timespec before;
    clock_gettime(CLOCK_REALTIME, &before);
    pthread_cond_timedwait(&f->c, &f->m, &slice);
    struct timespec after;
    clock_gettime(CLOCK_REALTIME, &after);
    uint64_t d = (uint64_t)(after.tv_sec - before.tv_sec) * 1000000000ull;
    if (after.tv_nsec >= before.tv_nsec) d += (uint64_t)(after.tv_nsec - before.tv_nsec);
    else d -= (uint64_t)(before.tv_nsec - after.tv_nsec);
    waited_ns += d;
    if (infinite && waited_ns >= 2000000000ull && waited_ns - d < 2000000000ull) {
      static unsigned sw;
      if (sw++ < 64) {
        uint32_t mw = 0xdeadbeef, cw = 0xdeadbeef;
        if (mutex_addr && mutex_addr + 4 <= nx_mem_size) memcpy(&mw, nx_mem + nx_g2p(mutex_addr, 4, c->pc), 4);
        if (cond_addr && cond_addr + 4 <= nx_mem_size) memcpy(&cw, nx_mem + nx_g2p(cond_addr, 4, c->pc), 4);
        fprintf(stderr, "[wk] stalled 2s: tid=%u cond=%#llx mutex=%#llx tag=%#x mword=%#x cword=%#x pc=%#llx lr=%#llx sp=%#llx\n",
                nx_host_tid(), (unsigned long long)cond_addr, (unsigned long long)mutex_addr,
                (unsigned)tag, mw, cw, (unsigned long long)c->pc,
                (unsigned long long)c->x[30], (unsigned long long)c->sp);
        nx_dump_guest_frames(c, "stk");
      }
    }
  }
  pthread_mutex_unlock(&f->m);
  if (me) me->waiting = 0;
  /* Horizon re-acquires the mutex on behalf of the waiter before returning. */
  if (mutex_addr) lock_reacquire(c, mutex_addr, tag);
  return result;
}

static void svc_signal_key(Ctx *c, uint64_t cond_addr, int32_t count) {
  NxFutex *f = futex_for(cond_addr);
  pthread_mutex_lock(&f->m);
  f->gen++;
  if (count <= 0) pthread_cond_broadcast(&f->c);
  else while (count-- > 0) pthread_cond_signal(&f->c);
  pthread_mutex_unlock(&f->m);
  (void)c;
}

/* Cross-part watch state for the TEMP DEBUG hooks in cpu.h (see the extern
   declarations there). One definition, shared by every lifted part. */
uint64_t nx_w_tbg;
uint64_t nx_w_dyn;
int nx_w_dynn;
uint64_t nx_w_scene;
int nx_w_scenen;
uint64_t nx_w_wrap;
int nx_w_wrapn;
uint64_t nx_w_q;
int nx_w_qn;
uint64_t nx_w_lp, nx_w_d8;
int nx_w_lpn, nx_w_d8n;
/* TEMP DEBUG: title-scene calc-node array base resolved at fn 0x24eec60. */
uint64_t nx_w_narr;
int nx_w_narrn;
int nx_w_g12n;
uint64_t nx_w_ev;
int nx_w_evn;
uint64_t nx_dlg_tgt, nx_dlg_this;
uint64_t nx_w_itm = 0xaaba4370ull;
int nx_w_itmn;
uint64_t nx_w_gate;
int nx_w_gaten;
int nx_w_tgpn;
uint64_t nx_w_tgs;
int nx_w_tgsn;
int nx_w_fsn;
uint64_t nx_w_fun;
int nx_w_funn;
uint64_t nx_w_node, nx_w_node2;
int nx_w_noden, nx_w_node2n;
uint64_t nx_w_req;
int nx_w_reqn;
int nx_w_rqn;
uint64_t nx_w_smobj;
int nx_w_tgn;
int nx_w_stn;
uint64_t nx_w_stl[8];

/* ---------- address arbiter (svcWaitForAddress / svcSignalToAddress) ----------
   Horizon's KAddressArbiter is the futex-like primitive under nn::os's
   LightEvent (and userspace mutexes). svc 0x34 blocks while a word matches a
   value; svc 0x35 updates the word and wakes up to `count` sleepers registered
   on that address. nn::os::LightEvent depends on this precisely: the loader
   clears its event, enqueues a decode slice, reads the next chunk and then
   waits; the decode worker signals after every slice. Dropping these SVCs (they
   used to return success immediately) let the loader overwrite a ring buffer
   the worker was still decoding. */
#define NX_ARB_SLOTS 256
typedef struct { uint64_t addr; int waiters; int tokens; } NxArbSlot;
static NxArbSlot g_arb[NX_ARB_SLOTS];
static pthread_mutex_t g_arb_m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_arb_c = PTHREAD_COND_INITIALIZER;
/* Registered waiters per address are exact (the signal side needs the number of
   sleepers to adjust the word for signal type 2), so slots are keyed by address
   and stay pinned until both sides drain. */
static NxArbSlot *arb_find(uint64_t addr) {
  for (int i = 0; i < NX_ARB_SLOTS; i++)
    if (g_arb[i].addr == addr) return &g_arb[i];
  return NULL;
}
static NxArbSlot *arb_get(uint64_t addr) {
  NxArbSlot *s = arb_find(addr);
  if (s) return s;
  for (int i = 0; i < NX_ARB_SLOTS; i++)
    if (!g_arb[i].addr) {
      g_arb[i].addr = addr; g_arb[i].waiters = 0; g_arb[i].tokens = 0;
      return &g_arb[i];
    }
  return NULL;
}

/* TEMP DEBUG: the boot thread parks on a LightEvent inside an engine job
   object (0xa06e35d8 at the stall). Dump the owner and the guest call chain so
   the missing signal can be attributed to a creator and a waiter. */
/* Toggle the arbiter word re-check separately from the physical keying: the
   300 s boot probe with the draw-capture build proves recheck=1 is safe
   (frames=211980 at 300 s, prog!=0 draws from ~164 s), so the lost-wakeup
   fix stays enabled. */
#define NX_ARB_RECHECK 1
#define NX_EVT_LO 0xa0000000ull
#define NX_EVT_HI 0xb0000000ull
static uint64_t evt_ld64(Ctx *c, uint64_t a) {
  return a + 8 <= nx_mem_size ? *(uint64_t *)(nx_mem + nx_g2p(a, 8, c->pc)) : 0ull;
}
static void nx_evt_dump(Ctx *c, uint64_t addr, int wait) {
  if (addr < NX_EVT_LO || addr >= NX_EVT_HI) return;
  static unsigned g_evw, g_evs;
  unsigned *cnt = wait ? &g_evw : &g_evs;
  if (*cnt >= 24) return;
  (*cnt)++;
  fprintf(stderr, "[ev%s] addr=%#llx tid=%u pc=%#llx lr=%#llx sp=%#llx fp=%#llx word=%#x\n",
          wait ? "w" : "s", (unsigned long long)addr, nx_host_tid(),
          (unsigned long long)c->pc, (unsigned long long)c->x[30],
          (unsigned long long)c->sp, (unsigned long long)c->x[29],
          (unsigned)nx_ld32(c, addr));
  for (int i = -8; i < 8; i++)
    fprintf(stderr, "[ev%s] %+06d: %#018llx\n", wait ? "w" : "s", i * 8,
            (unsigned long long)evt_ld64(c, addr + (uint64_t)i * 8));
  uint64_t obj = addr - 0x48;
  fprintf(stderr, "[ev%s] obj=%#llx vt=%#llx:", wait ? "w" : "s",
          (unsigned long long)obj, (unsigned long long)evt_ld64(c, obj));
  for (int i = 1; i < 16; i++)
    fprintf(stderr, " %#llx", (unsigned long long)evt_ld64(c, obj + (uint64_t)i * 8));
  fputc('\n', stderr);
  fprintf(stderr, "[ev%s] fp:", wait ? "w" : "s");
  uint64_t fp = c->x[29];
  for (int i = 0; i < 12 && fp && fp + 16 <= nx_mem_size; i++) {
    uint64_t prev = evt_ld64(c, fp), ret = evt_ld64(c, fp + 8);
    fprintf(stderr, " %#llx", (unsigned long long)ret);
    if (prev <= fp) break;
    fp = prev;
  }
  fputc('\n', stderr);
}

static uint32_t svc_wait_address_impl(Ctx *c, uint64_t addr, uint32_t type,
                                      uint32_t value, uint64_t timeout) {
  extern uint64_t nx_app_scene;
  nx_evt_dump(c, addr, 1);
  uint32_t *w = guest_u32(c, addr);
  /* Arbiter slots are keyed by the *physical* address: the same LightEvent can
     be reached through a virtual-pool alias (NX_ALIAS_BASE) on the signal side
     and through its identity mapping on the wait side, and a VA-keyed slot
     would lose that wakeup. */
  uint64_t arb_phys = (uint64_t)((uint8_t *)w - nx_mem);
  { /* TEMP DEBUG: wait on the scene's title/tile LightEvent (identity or alias). */
    static unsigned aw;
    if (nx_app_scene && arb_phys >= nx_app_scene + 0x900ull &&
        arb_phys < nx_app_scene + 0xa00ull && aw++ < 120)
      fprintf(stderr, "[aw] n=%u raw=%#llx phys=%#llx type=%u val=%#x word=%#x tid=%u lr=%#llx\n",
              aw, (unsigned long long)addr, (unsigned long long)arb_phys, (unsigned)type,
              (unsigned)value, (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED),
              nx_host_tid(), (unsigned long long)c->x[30]);
  }
  { /* TEMP DEBUG: who waits on the frame LightEvent, and from where? */
    static unsigned le;
    if (addr == 0x1496d500ull && le++ < 6) {
      fprintf(stderr, "[le] tid=%u lr=%#llx type=%u val=%#x to=%#llx word=%#x obj=",
              nx_host_tid(), (unsigned long long)c->x[30], (unsigned)type,
              (unsigned)value, (unsigned long long)timeout,
              (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED));
      for (int i = 0; i < 4; i++)
        fprintf(stderr, " %#x", (unsigned)(addr + 4 * i + 4 <= nx_mem_size
                                            ? *(uint32_t *)(nx_mem + nx_g2p(addr + 4 * i, 4, c->pc)) : 0u));
      fprintf(stderr, " stk=");
      for (int i = 0; i < 10; i++) {
        uint64_t a = c->sp + (uint64_t)i * 8;
        fprintf(stderr, " %#llx", (unsigned long long)(a + 8 <= nx_mem_size
                                     ? *(uint64_t *)(nx_mem + nx_g2p(a, 8, c->pc)) : 0ull));
      }
      fprintf(stderr, " fp=");
      uint64_t fp = c->x[29];
      for (int i = 0; i < 12 && fp && fp + 16 <= nx_mem_size; i++) {
        uint64_t prev = *(uint64_t *)(nx_mem + nx_g2p(fp, 8, c->pc));
        uint64_t ret = *(uint64_t *)(nx_mem + nx_g2p(fp + 8, 8, c->pc));
        fprintf(stderr, " %#llx", (unsigned long long)ret);
        if (prev <= fp) break;
        fp = prev;
      }
      fputc('\n', stderr);
    }
  }
  { /* TEMP DEBUG: WaitForAddress sites inside the title job body 0x1e12210. */
    static unsigned tw;
    uint64_t lr = c->x[30];
    if (lr >= 0x1e12210ull && lr < 0x1e17100ull) {
      tw++;
      if (tw <= 48 || (tw % 500) == 0) {
        fprintf(stderr, "[tw] n=%u addr=%#llx lr=%#llx sp=%#llx type=%u val=%#x word=%#x tid=%u\n",
                tw, (unsigned long long)addr, (unsigned long long)lr,
                (unsigned long long)c->sp, (unsigned)type, (unsigned)value,
                (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED), nx_host_tid());
      }
    }
  }
  int32_t val = (int32_t)value;
  int32_t v = (int32_t)__atomic_load_n(w, __ATOMIC_ACQUIRE);
  if (type == 1) {                    /* DecrementAndWaitIfLessThan */
    for (;;) {
      if (v >= val) return NX_RESULT_INVALID_STATE;
      uint32_t expected = (uint32_t)v, desired = (uint32_t)(v - 1);
      if (__atomic_compare_exchange_n(w, &expected, desired, 0,
                                      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        break;
      v = (int32_t)expected;
    }
  } else if (type == 2) {             /* WaitIfEqual */
    if (v != val) return NX_RESULT_INVALID_STATE;
  } else {                            /* WaitIfLessThan */
    if (v >= val) return NX_RESULT_INVALID_STATE;
  }
  int infinite = (timeout == ~0ull);
  struct timespec deadline;
  clock_gettime(CLOCK_REALTIME, &deadline);
  if (!infinite) {
    deadline.tv_sec += (time_t)(timeout / 1000000000ull);
    deadline.tv_nsec += (long)(timeout % 1000000000ull);
    if (deadline.tv_nsec >= 1000000000L) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000L; }
  }
  pthread_mutex_lock(&g_arb_m);
  /* The word above was sampled before the lock. A signaller that ran in that
     window saw no waiter registered here and only updated the word, so its
     wakeup would be lost. The signal side updates the word under g_arb_m, so
     re-checking now closes the race: either the word still matches and the
     signaller will find our registration, or the wait is already satisfied
     and must not sleep. */
  {
    int32_t v2 = (int32_t)__atomic_load_n(w, __ATOMIC_ACQUIRE);
    int satisfied = (type == 2) ? (v2 != val) : (v2 >= val);
    if (satisfied) {
      pthread_mutex_unlock(&g_arb_m);
      return NX_RESULT_INVALID_STATE;
    }
  }
  NxArbSlot *s = arb_get(arb_phys);
  if (!s) {  /* table full: do not fabricate a wake, but never wedge either */
    pthread_mutex_unlock(&g_arb_m);
    { static unsigned of; if (of++ < 4)
        fprintf(stderr, "[arb] wait-for-address table full addr=%#llx\n",
                (unsigned long long)addr); }
    return NX_RESULT_INVALID_STATE;
  }
  s->waiters++;
  GuestThread *me = gt_ctx(c);
  if (me) {
    me->w_cond = addr; me->w_mutex = 0; me->w_tag = type;
    me->w_since_ms = nx_now_ms(); me->waiting = 1;
  } else {
    nx_boot_wait_addr = addr;
    nx_boot_wait_word = (uint32_t)__atomic_load_n(w, __ATOMIC_RELAXED);
  }
  uint32_t result = NX_RESULT_TIMEOUT;
  uint64_t waited_ns = 0;
  for (;;) {
    if (s->tokens > 0) { s->tokens--; result = 0; break; }
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    if (!infinite && (now.tv_sec > deadline.tv_sec ||
        (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec)))
      break;
#if NX_ARB_RECHECK
    { /* The word is the source of truth: a signaller that could not find this
         slot (different address key, or signalled before we registered) still
         changes it, and the condition no longer holding means "already
         signalled". Re-check on every loop turn so the wakeup cannot be lost. */
      int32_t v3 = (int32_t)__atomic_load_n(w, __ATOMIC_ACQUIRE);
      int ready = (type == 2) ? (v3 != val) : (v3 >= val);
      if (ready) { result = NX_RESULT_INVALID_STATE; break; }
    }
#endif
    struct timespec slice;
    if (infinite) {  /* long waits are sliced so a lost wake stays visible */
      slice = now; slice.tv_nsec += 200000000L;
      if (slice.tv_nsec >= 1000000000L) { slice.tv_sec++; slice.tv_nsec -= 1000000000L; }
      if (waited_ns >= 10000000000ull) {
        static unsigned st; if (st++ < 8)
          fprintf(stderr, "[arb] wait-for-address stalled 10s addr=%#llx val=%#x type=%u tid=%u\n",
                  (unsigned long long)addr, (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED),
                  (unsigned)type, nx_host_tid());
        waited_ns = 0;   /* keep waiting: the guest has no timeout to return to */
      }
      waited_ns += 200000000ull;
    } else {
      slice = deadline;
    }
    pthread_cond_timedwait(&g_arb_c, &g_arb_m, &slice);
  }
  s->waiters--;
  if (me) me->waiting = 0;
  if (!s->waiters && !s->tokens) s->addr = 0;
  pthread_mutex_unlock(&g_arb_m);
  return result;
}

/* TEMP DEBUG: log scene-event wait return codes (0=token wake, fa01=word recheck, ea01=timeout). */
static uint32_t svc_wait_address(Ctx *c, uint64_t addr, uint32_t type,
                                 uint32_t value, uint64_t timeout) {
  uint32_t r = svc_wait_address_impl(c, addr, type, value, timeout);
  static unsigned n;
  if (addr >= 0xa0000000ull && addr < 0xb0000000ull && n++ < 200)
    fprintf(stderr, "[war] addr=%#llx type=%u val=%#x res=%#x tid=%u\n",
            (unsigned long long)addr, (unsigned)type, (unsigned)value,
            (unsigned)r, nx_host_tid());
  return r;
}

static uint32_t svc_signal_address(Ctx *c, uint64_t addr, uint32_t type,
                                   uint32_t value, int32_t count) {
  extern uint64_t nx_app_scene;
  nx_evt_dump(c, addr, 0);
  uint32_t *w = guest_u32(c, addr);
  uint64_t arb_phys = (uint64_t)((uint8_t *)w - nx_mem);
  { /* TEMP DEBUG: signal to the scene's title/tile LightEvent (identity or alias). */
    static unsigned asg;
    if (nx_app_scene && arb_phys >= nx_app_scene + 0x900ull &&
        arb_phys < nx_app_scene + 0xa00ull && asg++ < 120)
      fprintf(stderr, "[ag] n=%u raw=%#llx phys=%#llx type=%u val=%#x count=%d word=%#x tid=%u lr=%#llx\n",
              asg, (unsigned long long)addr, (unsigned long long)arb_phys, (unsigned)type,
              (unsigned)value, (int)count, (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED),
              nx_host_tid(), (unsigned long long)c->x[30]);
  }
  uint32_t result = 0;
  pthread_mutex_lock(&g_arb_m);
  NxArbSlot *s = arb_find(arb_phys);
  int nw = s ? s->waiters : 0;
  if (type == 1) {                    /* IncrementAndSignalIfEqual */
    uint32_t expected = value;
    if (!__atomic_compare_exchange_n(w, &expected, value + 1, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      result = NX_RESULT_INVALID_STATE;
  } else if (type == 2) {             /* ModifyByWaitingCountAndSignalIfEqual */
    int32_t nv = (nw == 0) ? (int32_t)value + 1
               : (count > 0 && nw <= count) ? (int32_t)value - 1 : (int32_t)value;
    uint32_t expected = value;
    if (!__atomic_compare_exchange_n(w, &expected, (uint32_t)nv, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      result = NX_RESULT_INVALID_STATE;
  }
  if (result == 0 && s) {
    int n = (count <= 0 || count > nw) ? nw : count;
    if (n > 0) { s->tokens += n; pthread_cond_broadcast(&g_arb_c); }
  }
  pthread_mutex_unlock(&g_arb_m);
  return result;
}

void nx_hle_unresolved(Ctx *c, uint64_t addr) {
  static unsigned count;
  if (count++ < 32) {
    extern const char *nx_loader_stub_name(uint64_t);
    fprintf(stderr, "[hle] unresolved stub called: %s (%#llx pc=%#llx)\n",
            nx_loader_stub_name(addr), (unsigned long long)addr, (unsigned long long)c->pc);
  }
  c->x[0] = 0;
}

static void guest_str(char *dst, size_t cap, uint64_t addr, uint64_t maxlen) {
  size_t i = 0;
  while (i + 1 < cap && i < maxlen) {
    if (addr + i >= nx_mem_size) break;
    char ch = (char)nx_mem[addr + i];
    if (!ch) break;
    dst[i] = ch; i++;
  }
  dst[i] = 0;
}

/* TEMP DEBUG: where does the boot thread spend its svc calls? Keyed by
   (svc, return address) so a periodic wait can be attributed to a call site. */
static struct { uint32_t imm; uint64_t lr, n; } g_svc_sites[512];
EMSCRIPTEN_KEEPALIVE
void nx_svc_hist_dump(void) {
  fprintf(stderr, "[sh] --- svc sites ---\n");
  for (unsigned i = 0; i < 512; i++)
    if (g_svc_sites[i].n)
      fprintf(stderr, "[sh] svc=%#04x lr=%#llx n=%llu\n", g_svc_sites[i].imm,
              (unsigned long long)g_svc_sites[i].lr, (unsigned long long)g_svc_sites[i].n);
  memset(g_svc_sites, 0, sizeof g_svc_sites);
}

void nx_svc(Ctx *c, uint32_t imm) {
  if (imm < 0x100 && nx_is_boot_thread()) {
    uint32_t h = (imm * 31u + (uint32_t)(c->x[30] >> 2) * 2654435761u) & 511;
    for (unsigned k = 0; k < 8; k++) {
      uint32_t i = (h + k) & 511;
      if (!g_svc_sites[i].n || (g_svc_sites[i].imm == imm && g_svc_sites[i].lr == c->x[30])) {
        g_svc_sites[i].imm = imm; g_svc_sites[i].lr = c->x[30]; g_svc_sites[i].n++;
        break;
      }
    }
  }
  if (c->sp & 0xF) {
    static unsigned spbad;
    if (spbad++ < 8)
      fprintf(stderr, "[nx] MISALIGNED SP sp=%#llx pc=%#llx svc=%#x\n",
              (unsigned long long)c->sp, (unsigned long long)c->pc, imm);
  }
  if (nx_ipc_svc(c, imm, c->x)) return;
  static unsigned seen[0x100];
  static uint32_t next_handle = 0x100;
  uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2], x3 = c->x[3];
  if (imm < 0x100 && seen[imm]++ == 0)
    fprintf(stderr, "[svc] first #%#x pc=%#llx x0=%#llx x1=%#llx x2=%#llx x3=%#llx\n",
            imm, (unsigned long long)c->pc, (unsigned long long)x0,
            (unsigned long long)x1, (unsigned long long)x2, (unsigned long long)x3);
  switch (imm) { /* TEMP DEBUG: remember synchronization history for [ring] dumps. */
    case 0x08: case 0x09: case 0x0a: case 0x0b:
    case 0x11: case 0x12: case 0x16: case 0x17: case 0x18: case 0x19:
    case 0x1a: case 0x1b: case 0x1c: case 0x1d:
      nx_sync_rec(imm, x0, x1, x2, c->pc);
      break;
    default: break;
  }
  switch (imm) {
    case 0x01: { /* SetHeapSize(out, size) */
      uint64_t size = x1;
      const uint64_t image = GUEST_MODULES_END;
      const uint64_t pool = GUEST_HEAP_END;
      const uint64_t heap_base = GUEST_HEAP_BASE;
      if (size > pool - image || size > nx_mem_size - heap_base || (size & 0x1FFFFF)) {
        c->x[0] = 0xd401; c->x[1] = 0;
      } else {
        g_heap_size = size;
        c->x[0] = 0; c->x[1] = heap_base;
      }
      break;
    }
    case 0x02: case 0x03: c->x[0] = 0; break;  /* SetMemoryPermission / Attribute */
    case 0x04: case 0x05: { /* MapMemory(dst, src, size) / UnmapMemory(dst, size) */
      static unsigned mc;
      if (mc++ < 16)
        fprintf(stderr, "[sync] svc%#x MapMemory dst=%#llx src=%#llx size=%#llx tid=%p\n",
                imm, (unsigned long long)x0, (unsigned long long)x1, (unsigned long long)x2,
                (void *)(uintptr_t)pthread_self());
      if (imm == 0x05) {
        /* Horizon's UnmapMemory is (dst, src, size). */
        uint64_t dst = x0, size = (x2 + 0xFFF) & ~0xFFFull;
        unsigned found = g_stack_map_count;
        for (unsigned i = 0; i < g_stack_map_count; i++)
          if (g_stack_maps[i].dst == dst && g_stack_maps[i].size == size) { found = i; break; }
        if (found == g_stack_map_count) { c->x[0] = 0xd401; break; }
        StackMap *m = &g_stack_maps[found];
        if (m->src) {
          uint64_t d = nx_g2p(m->dst, (size_t)m->size, c->pc), s = nx_g2p(m->src, (size_t)m->size, c->pc);
          memcpy(nx_mem + s, nx_mem + d, (size_t)m->size);
        }
        g_stack_maps[found] = g_stack_maps[--g_stack_map_count];
        nx_free_space(dst, size);
        c->x[0] = 0; break;
      }
      {
        uint64_t dst = x0, src = x1, size = x2;
        uint64_t msize = (size + 0xFFF) & ~0xFFFull; /* Horizon rounds the size to pages */
        if (!size || ((dst | src) & 0xFFF)) {
          static unsigned fa; if (fa++ < 10) fprintf(stderr, "[sync] MapMemory FAIL align dst=%#llx src=%#llx size=%#llx\n", (unsigned long long)dst, (unsigned long long)src, (unsigned long long)size);
          c->x[0] = 0xcc01; break; }
        int dst_ok = dst >= GUEST_STACK_REGION && msize <= GUEST_STACK_REGION_SIZE &&
                     dst - GUEST_STACK_REGION <= GUEST_STACK_REGION_SIZE - msize;
        int src_zero = src == 0; /* anonymous alias stack: nothing to copy */
        int in_heap = g_heap_size && src >= GUEST_HEAP_BASE && msize <= g_heap_size &&
                      src - GUEST_HEAP_BASE <= g_heap_size - msize;
        int in_alias = src >= NX_ALIAS_BASE && msize <= NX_ALIAS_SIZE &&
                       src - NX_ALIAS_BASE <= NX_ALIAS_SIZE - msize;
        if (!dst_ok || (!src_zero && !in_heap && !in_alias)) { c->x[0] = 0xdc01;
          { static unsigned f1; if (f1++ < 20) fprintf(stderr, "[sync] MapMemory FAIL range dst=%#llx src=%#llx size=%#llx heap=%#llx\n", (unsigned long long)x0, (unsigned long long)x1, (unsigned long long)x2, (unsigned long long)g_heap_size); }
          break; }
        if (in_alias && !src_zero) {
          unsigned p = (unsigned)((src - NX_ALIAS_BASE) >> 12);
          int ok = 1;
          for (uint64_t i = 0; i < msize / 0x1000; i++) if (!g_alias_committed[p + i]) ok = 0;
          if (!ok) {
            static unsigned fb; if (fb++ < 10) fprintf(stderr, "[sync] MapMemory FAIL alias src=%#llx size=%#llx\n", (unsigned long long)src, (unsigned long long)size);
            c->x[0] = 0xdc01; break; }
        }
        int overlap = 0;
        for (unsigned i = 0; i < g_stack_map_count; i++) {
          StackMap *m = &g_stack_maps[i];
          if (dst < m->dst + m->size && m->dst < dst + msize) overlap = 1;
          if (!src_zero && m->src && src < m->src + m->size && m->src < src + msize) overlap = 1;
        }
        if (overlap) {
          static unsigned fc;
          if (fc++ < 10) {
            fprintf(stderr, "[sync] MapMemory FAIL overlap dst=%#llx src=%#llx size=%#llx maps=%u:", (unsigned long long)dst, (unsigned long long)src, (unsigned long long)size, g_stack_map_count);
            for (unsigned i = 0; i < g_stack_map_count; i++) {
              StackMap *m = &g_stack_maps[i];
              int od = dst < m->dst + m->size && m->dst < dst + size;
              int os = src < m->src + m->size && m->src < src + size;
              fprintf(stderr, " [%u dst=%#llx src=%#llx size=%#llx%s%s]", i,
                      (unsigned long long)m->dst, (unsigned long long)m->src, (unsigned long long)m->size,
                      od ? " DST" : "", os ? " SRC" : "");
            }
            fputc('\n', stderr);
          }
          c->x[0] = 0xdc01; break; }
        if (g_stack_map_count == MAX_STACK_MAPS) {
          static unsigned fd; if (fd++ < 5) fprintf(stderr, "[sync] MapMemory FAIL full\n");
          c->x[0] = 0xd401; break; }
        uint64_t d = nx_g2p(dst, (size_t)msize, c->pc);
        if (src_zero) memset(nx_mem + d, 0, (size_t)msize);
        else {
          uint64_t s = nx_g2p(src, (size_t)msize, c->pc);
          { extern void nx_scan_tagged(Ctx *, uint64_t, uint64_t, const char *);
            nx_scan_tagged(c, src, size, "mapmem-src"); }
          memcpy(nx_mem + d, nx_mem + s, (size_t)size);
          { extern void nx_scan_tagged(Ctx *, uint64_t, uint64_t, const char *);
            nx_scan_tagged(c, dst, size, "mapmem-dst"); }
        }
        /* MapMemory uses host copies/fills rather than lifted stores. */
        if (nx_write_trace_enabled) nx_write_trace_span(c, dst, d, (size_t)(src_zero ? msize : size), 5);
        g_stack_maps[g_stack_map_count].dst = dst;
        g_stack_maps[g_stack_map_count].src = src;
        g_stack_maps[g_stack_map_count].size = msize;
        g_stack_map_count++;
        c->x[0] = 0; break;
      }
    }
    case 0x06: { /* QueryMemory(out, addr) */
      static unsigned qc;
      if (qc++ < 0)
        fprintf(stderr, "[sync] QueryMemory x0=%#llx x1=%#llx x2=%#llx x3=%#llx pc=%#llx\n",
                (unsigned long long)x0, (unsigned long long)x1,
                (unsigned long long)x2, (unsigned long long)x3, (unsigned long long)c->pc);
      /* Nintendo's SVC #6 wrapper: X0 = MemoryInfo out, X1 = Result out,
         X2 = address to query. */
      uint64_t addr = x2;
      uint64_t base = addr & ~0xFFFull, size = 0x1000;
      uint32_t state = 0, perm = 0, attr = 0;
      if (addr >= GUEST_HEAP_BASE && addr < GUEST_HEAP_BASE + g_heap_size) {
        base = GUEST_HEAP_BASE; size = g_heap_size; state = 5; perm = 3;
      } else if (addr < GUEST_MODULES_BASE) {
        /* Free window below the module image: the SDK's ASLR allocator
           (AddressSpaceAllocator over GetInfo 12/13) hands out shared-memory
           and alias-stack addresses here. */
        base = 0; size = GUEST_MODULES_BASE; state = 0; perm = 0;
      } else if (addr < GUEST_MODULES_END) {
        base = GUEST_MODULES_BASE; size = GUEST_MODULES_END - GUEST_MODULES_BASE; state = 2; perm = 3;
      } else if (addr < GUEST_EXC_CTX) {
        base = GUEST_TLS; size = GUEST_EXC_CTX - GUEST_TLS; state = 0xc; perm = 3;
      } else if (addr < GUEST_STACK_REGION) {
        base = GUEST_EXC_CTX; size = GUEST_STACK_REGION - GUEST_EXC_CTX; state = 2; perm = 3;
      } else if (addr < GUEST_MAIN_STACK_TOP) {
        /* thread stack region: free unless a moved stack lives there (checked below) */
        base = GUEST_STACK_REGION; size = GUEST_STACK_REGION_SIZE;
      } else if (addr >= NX_ALIAS_BASE && addr < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
        unsigned p = (unsigned)((addr - NX_ALIAS_BASE) >> 12), lo = p, hi = p + 1;
        int m0 = g_alias_committed[p];
        while (lo > 0 && g_alias_committed[lo - 1] == m0) lo--;
        while (hi < (NX_ALIAS_SIZE >> 12) && g_alias_committed[hi] == m0) hi++;
        base = NX_ALIAS_BASE + (uint64_t)lo * 0x1000;
        size = (uint64_t)(hi - lo) * 0x1000;
        state = m0 ? 5 : 0; perm = m0 ? 3 : 0;
      }
      for (unsigned i = 0; i < g_stack_map_count; i++) {
        StackMap *m = &g_stack_maps[i];
        if (addr >= m->dst && addr < m->dst + m->size) { base = m->dst; size = m->size; state = 0xb; perm = 3; attr = 0; break; }
        if (m->src && addr >= m->src && addr < m->src + m->size) { base = m->src; size = m->size; state = 5; perm = 0; attr = 4; break; }
      }
      {
        static unsigned ql;
        if (addr >= GUEST_STACK_REGION && addr < GUEST_MAIN_STACK_TOP && ql++ < 200)
          fprintf(stderr, "[sync] QueryMemory stack addr=%#llx state=%u base=%#llx size=%#llx\n",
                  (unsigned long long)addr, state, (unsigned long long)base, (unsigned long long)size);
      }
      struct { uint64_t base, size; uint32_t state, attr, perm, device, ipc, pad; } info =
        {base, size, state, attr, perm, 0, 0, 0};
      if (x0 && x0 + sizeof info <= nx_mem_size) memcpy(nx_mem + x0, &info, sizeof info);
      c->x[0] = 0; c->x[1] = 0; break;
    }
    case 0x07: fprintf(stderr, "[svc] ExitProcess\n"); abort(); break;
    case 0x08: { /* CreateThread(out, entry, arg, stacktop, prio, mask) */
      { static unsigned ct; if (ct++ < 60)
          fprintf(stderr, "[ct] type=%#llx entry=%#llx arg=%#llx sp=%#llx tid=%u\n",
                  (unsigned long long)x0, (unsigned long long)x1,
                  (unsigned long long)x2, (unsigned long long)x3, nx_host_tid()); }
      if (x1 == 0x432e240ull && x2 && x2 + 0x78ull <= nx_mem_size) {
        static unsigned ca;
        if (ca++ < 24) {
          fprintf(stderr, "[ct] arg%#llx:", (unsigned long long)x2);
          for (int i = 0; i < 15; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + x2 + (uint64_t)i * 8)));
          fputc('\n', stderr);
        }
      }
      /* SVC 0x08 receives its ideal core in w5, not in the stack argument.
         Reject invalid ids before consuming a thread/TLS reservation. */
      NxCoreState core;
      uint32_t result = nx_core_init(&core, (int32_t)c->x[5]);
      if (result) { c->x[0] = result; c->x[1] = 0; break; }
      int h = thread_create(x1, x2, x3, &core);
      c->x[0] = h ? 0 : NX_RESULT_OUT_OF_RESOURCE; c->x[1] = (uint64_t)h; break;
    }
    case 0x09: { /* StartThread(handle) */
      int rc = thread_start((uint32_t)x0);
      c->x[0] = rc == 0 ? 0 : (rc > 0 ? NX_RESULT_OUT_OF_RESOURCE : 0xd01ull); break;
    }
    case 0x0a: {
      fprintf(stderr, "[gt] ExitThread tid=%p\n", (void *)(uintptr_t)pthread_self());
      c->x[0] = 0; break;
    }
    case 0x0b: {                        /* SleepThread(ns) */
      int64_t ns = (int64_t)x0;
      if (ns > 0) {
        long us = (long)(ns / 1000);
        if (us > 10000) us = 10000;
        if (us > 0) usleep((useconds_t)us);
      } else {
        sched_yield();
      }
      c->x[0] = 0; break;
    }
    case 0x0c: c->x[0] = 0; c->x[1] = 44; break;
    case 0x0e: { /* GetThreadCoreMask(out ideal, out mask, handle) */
      /* The input handle is x2; x1/x2 become the returned ideal and mask.
         Keep zeroed outputs on failure and propagate the real Result in x0. */
      NxCoreState core = {0};
      uint32_t result = thread_core_get(c, (uint32_t)x2, &core);
      c->x[0] = result; c->x[1] = (uint32_t)core.ideal; c->x[2] = core.mask;
      break;
    }
    case 0x0f: /* SetThreadCoreMask(handle, ideal, mask) */
      c->x[0] = thread_core_set(c, (uint32_t)x0, (int32_t)x1, x2); break;
    case 0x10: { /* GetCurrentProcessorNumber: a core index, not a Result. */
      /* Use the running Ctx identity; an unknown context is a kernel-model
         error and must not silently become another core-zero observation. */
      NxCoreState core = {0};
      uint32_t result = thread_core_get(c, NX_CORE_CURRENT_HANDLE, &core);
      if (result) nx_fault(0, 0, c->pc, "current core context");
      c->x[0] = (uint32_t)core.current; break;
    }
    case 0x11: nx_event_signal((uint32_t)x0); c->x[0] = 0; break;      /* SignalEvent */
    case 0x12: case 0x17: nx_event_reset((uint32_t)x0); c->x[0] = 0; break; /* ClearEvent / ResetSignal */
    case 0x13: { /* MapSharedMemory(handle, addr, size, perm) */
      uint64_t addr = x1, size = x2;
      if (addr && size && addr + size <= nx_mem_size) {
        uint64_t p = nx_g2p(addr, (size_t)size, c->pc);
        fprintf(stderr, "[svc] mapshmem h=%#llx addr=%#llx size=%#llx perm=%#llx b=%08x %08x %08x %08x\n",
                (unsigned long long)x0, (unsigned long long)addr, (unsigned long long)size,
                (unsigned long long)x3, *(uint32_t *)(nx_mem + p), *(uint32_t *)(nx_mem + p + 4),
                *(uint32_t *)(nx_mem + p + 8), *(uint32_t *)(nx_mem + p + 12));
        /* Shared-memory objects are service-owned and not modelled; publish a
           fresh page so clients never observe unrelated heap or stack bytes
           through the mapping (the time service seqlock asserts on a torn
           snapshot). */
        memset(nx_mem + p, 0, (size_t)size);
      }
      c->x[0] = 0; break;
    }
    case 0x14: c->x[0] = 0; break;
    case 0x15: c->x[0] = 0; break;
    case 0x16: nx_event_close((uint32_t)x0); thread_close((uint32_t)x0); c->x[0] = 0; break;
    case 0x18: { /* WaitSynchronizationN(out_index, handles, count, timeout)
                    kernel ABI: x0 = out index, x1 = handle array, w2 = count,
                    x3 = timeout ns (-1 infinite), w4 = wait_all; returns the
                    result code in x0 and the signalling index in x1. */
      uint64_t out = c->x[0], hp = c->x[1];
      uint32_t n = (uint32_t)c->x[2];
      uint64_t timeout = c->x[3];
      static unsigned wc;
      if (wc++ < 40) {
        uint32_t h0 = 0;
        if (hp && hp + 4 <= nx_mem_size) memcpy(&h0, nx_mem + hp, 4);
        fprintf(stderr, "[sync] WaitSynchronizationN tid=%p out=%#llx h[0]=%#x n=%u timeout=%#llx\n",
                (void *)(uintptr_t)pthread_self(), (unsigned long long)out,
                h0, n, (unsigned long long)timeout);
      }
      uint32_t hs[8], idx = 0, rc = 0;
      if (!hp || n == 0 || n > 8 || hp + (uint64_t)n * 4 > nx_mem_size) {
        c->x[0] = 0xe01; c->x[1] = 0; break;
      }
      { uint64_t p = nx_g2p(hp, (size_t)n * 4, c->pc); memcpy(hs, nx_mem + p, n * 4); }
      /* Model what we can: kernel events block until signalled; thread handles
         block until the guest thread exits (join).  Sessions and other handle
         types are reported as signalled, preserving the old non-blocking
         behaviour. */
      int ev = -1, th = -1;
      for (uint32_t i = 0; i < n; i++) {
        if (nx_event_known(hs[i])) { ev = (int)i; break; }
        if (gt_lookup(hs[i]) >= 0) th = (int)i;
      }
      { /* TEMP DEBUG: main-thread waits and thread joins */
        static unsigned wl;
        int is_main = g_boot_pt_set && pthread_equal(pthread_self(), g_boot_pt);
        if ((is_main || th >= 0) && wl < 300) {
          wl++;
          fprintf(stderr, "[sync] W%s tid=%u n=%u h0=%#x h1=%#x to=%#llx ev=%d th=%d\n",
                  is_main ? "M" : "", nx_host_tid(), n,
                  n > 0 ? hs[0] : 0, n > 1 ? hs[1] : 0,
                  (unsigned long long)timeout, ev, th);
        }
      }
      if (ev >= 0) {
        rc = nx_event_wait(hs[ev], timeout);
        idx = (uint32_t)ev;
      } else if (th >= 0) {
        thread_wait(hs[th]);
        idx = (uint32_t)th;
      }
      if (out && out + 4 <= nx_mem_size) nx_st32(c, out, idx);
      c->x[0] = rc; c->x[1] = idx;
      break;
    }
    case 0x19: { /* WaitSynchronization(handle, timeout) — the single-handle form
                    is what nn::os uses for Event/Semaphore waits; it must block
                    like the N-handle form instead of falling through to the
                    "unimplemented -> success" default. */
      uint32_t h = (uint32_t)x0;
      uint64_t timeout = x1;
      { static unsigned wl;
        if (wl++ < 200)
          fprintf(stderr, "[sync] W1 h=%#x to=%#llx tid=%p\n", h,
                  (unsigned long long)timeout, (void *)(uintptr_t)pthread_self()); }
      if (nx_event_known(h)) c->x[0] = nx_event_wait(h, timeout);
      else if (gt_lookup(h) >= 0) {
        thread_wait(h); c->x[0] = 0;
      } else c->x[0] = 0;
      break;
    }
    case 0x1a: case 0x1b: case 0x1c: case 0x1d: {
      static unsigned sc;
      if (sc++ < 0) {
        uint32_t lv = 0xdeadbeef;
        if (x1 + 4 <= nx_mem_size) memcpy(&lv, nx_mem + nx_g2p(x1, 4, c->pc), 4);
        fprintf(stderr, "[sync] svc%#x tid=%p x0=%#llx x1=%#llx x2=%#llx x3=%#llx word=%#x\n",
                imm, (void *)(uintptr_t)pthread_self(), (unsigned long long)x0,
                (unsigned long long)x1, (unsigned long long)x2, (unsigned long long)x3, lv);
      }
      if (imm == 0x1a) {
        { static unsigned ar; if (ar++ < 300) {
            uint32_t wv = 0xdeadbeef;
            if (x1 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x1, 4, c->pc), 4);
            fprintf(stderr, "[arb] L pc=%#llx lock=%#llx tag=%#x x0=%#llx word=%#x tls=%#llx\n",
                    (unsigned long long)c->pc, (unsigned long long)x1, (unsigned)x2,
                    (unsigned long long)x0, wv,
                    (unsigned long long)c->tpidrro_el0); } }
        svc_arbitrate_lock(c, x1, (uint32_t)x2);
      }
      else if (imm == 0x1b) {
        { static unsigned au; if (au++ < 300) {
            uint32_t wv = 0xdeadbeef;
            if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
            fprintf(stderr, "[arb] U pc=%#llx lock=%#llx word=%#x lr=%#llx tls=%#llx\n",
                    (unsigned long long)c->pc, (unsigned long long)x0, wv,
                    (unsigned long long)c->x[30],
                    (unsigned long long)c->tpidrro_el0); } }
        svc_arbitrate_unlock(c, x0);
      }
      else if (imm == 0x1c) {
        { static unsigned wk, wks;
          int hot = (x1 == 0x1ae076a4ull || x1 == 0x1ae076a8ull) ||
                    (x1 >= 0xa0000000ull && x1 < 0xb0000000ull);
          if (hot ? (wks++ < 4000) : (wk++ < 400))
            fprintf(stderr, "[wk]%s pc=%#llx mutex=%#llx cond=%#llx tag=%#x to=%#llx tls=%#llx\n",
                    hot ? "*" : "",
                    (unsigned long long)c->pc, (unsigned long long)x0,
                    (unsigned long long)x1, (unsigned)x2, (unsigned long long)x3,
                    (unsigned long long)c->tpidrro_el0); }
        if (nx_stall_trace) {
          static unsigned wt;
          if (wt++ < 4000) {
            uint32_t wv = 0xdeadbeef;
            if (x1 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x1, 4, c->pc), 4);
            fprintf(stderr, "[wks] tid=%u mutex=%#llx cond=%#llx tag=%#x to=%#llx word=%#x lr=%#llx pc=%#llx\n",
                    nx_host_tid(), (unsigned long long)x0, (unsigned long long)x1,
                    (unsigned)x2, (unsigned long long)x3, wv,
                    (unsigned long long)c->x[30], (unsigned long long)c->pc);
          }
        }
        { static unsigned qw; /* TEMP DEBUG: load-job queue cond waits */
          if ((x1 == 0x1496d408ull || x1 == 0x1486c408ull) && qw++ < 200) {
            uint32_t mw = 0xdeadbeef, cw = 0xdeadbeef;
            if (x0 + 4 <= nx_mem_size) memcpy(&mw, nx_mem + nx_g2p(x0, 4, c->pc), 4);
            if (x1 + 4 <= nx_mem_size) memcpy(&cw, nx_mem + nx_g2p(x1, 4, c->pc), 4);
            fprintf(stderr, "[q1w] tid=%u mutex=%#llx mw=%#x cond=%#llx cw=%#x tag=%#x to=%#llx lr=%#llx\n",
                    nx_host_tid(), (unsigned long long)x0, mw,
                    (unsigned long long)x1, cw, (unsigned)x2,
                    (unsigned long long)x3, (unsigned long long)c->x[30]);
          }
        }
        c->x[0] = svc_wait_key(c, x0, x1, (uint32_t)x2, x3);
        { static unsigned wr;
          if ((x1 == 0x1ae076a4ull || x1 == 0x1ae076a8ull) && wr++ < 4000)
            fprintf(stderr, "[wkr]%s tid=%u cond=%#llx tag=%#x res=%#llx\n",
                    (x1 == 0x1ae076a4ull || x1 == 0x1ae076a8ull) ? "*" : "",
                    nx_host_tid(), (unsigned long long)x1, (unsigned)x2,
                    (unsigned long long)c->x[0]); }
        goto svc_keys_done;
      } else {
        { static unsigned sg, sgs;
          int hot = (x0 == 0x1ae076a4ull || x0 == 0x1ae076a8ull) ||
                    (x0 >= 0xa0000000ull && x0 < 0xb0000000ull);
          if (hot ? (sgs++ < 4000) : (sg++ < 400))
            fprintf(stderr, "[sg]%s pc=%#llx cond=%#llx n=%d lr=%#llx tls=%#llx\n",
                    hot ? "*" : "",
                    (unsigned long long)c->pc, (unsigned long long)x0,
                    (int32_t)x1, (unsigned long long)c->x[30],
                    (unsigned long long)c->tpidrro_el0); }
        if ((c->x[30] == 0x4325edcull || c->x[30] == 0x4324fbcull)) {
          static unsigned sk;
          uint32_t wv = 0xdeadbeef;
          if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
          if (sk++ < 200)
            fprintf(stderr, "[sk2] pc=%#llx lr=%#llx key=%#llx n=%d word=%#x tid=%u\n",
                    (unsigned long long)c->pc, (unsigned long long)c->x[30],
                    (unsigned long long)x0, (int32_t)x1, wv, nx_host_tid());
        }
        if (nx_stall_trace) {
          static unsigned stt;
          if (stt++ < 4000) {
            uint32_t wv = 0xdeadbeef;
            if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
            fprintf(stderr, "[sgs] tid=%u cond=%#llx n=%d word=%#x lr=%#llx pc=%#llx\n",
                    nx_host_tid(), (unsigned long long)x0, (int32_t)x1, wv,
                    (unsigned long long)c->x[30], (unsigned long long)c->pc);
          }
        }
        { static unsigned qs; /* TEMP DEBUG: load-job queue cond signals */
          if ((x0 == 0x1496d408ull || x0 == 0x1486c408ull) && qs++ < 200) {
            uint32_t cw = 0xdeadbeef;
            if (x0 + 4 <= nx_mem_size) memcpy(&cw, nx_mem + nx_g2p(x0, 4, c->pc), 4);
            fprintf(stderr, "[q1s] tid=%u cond=%#llx cw=%#x n=%d lr=%#llx\n",
                    nx_host_tid(), (unsigned long long)x0, cw, (int32_t)x1,
                    (unsigned long long)c->x[30]);
          }
        }
        svc_signal_key(c, x0, (int32_t)x1);
      }
      c->x[0] = 0;
    svc_keys_done: break;
    }
    case 0x1e: c->x[0] = nx_read_counter(); break;
    case 0x24: c->x[0] = 0; c->x[1] = 1; break;
    case 0x25: c->x[0] = 0; c->x[1] = (uint64_t)(uintptr_t)pthread_self(); break;
    case 0x26: {                        /* Break */
      uint32_t reason = 0;
      if (x1 && x2 >= 4 && x1 + 4 <= nx_mem_size) memcpy(&reason, nx_mem + x1, 4);
      fprintf(stderr, "[svc] regs at Break: x0=%#llx x1=%#llx x2=%#llx x3=%#llx x19=%#llx x20=%#llx x21=%#llx x22=%#llx\n",
              (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2],
              (unsigned long long)c->x[3], (unsigned long long)c->x[19], (unsigned long long)c->x[20],
              (unsigned long long)c->x[21], (unsigned long long)c->x[22]);
      fprintf(stderr, "[svc] Break reason=%#llx result=%#x pc=%#llx lr=%#llx fp=%#llx — SDK assert (unimplemented service reply)\n",
              (unsigned long long)x0, reason, (unsigned long long)c->pc,
              (unsigned long long)c->x[30], (unsigned long long)c->x[29]);
      /* TEMP DEBUG: diag::Abort(result*) hands the result pointer in x1. */
      if (x2 == 4 && x1 && x1 + 4 <= nx_mem_size) {
        uint32_t rv = 0; memcpy(&rv, nx_mem + x1, 4);
        fprintf(stderr, "[svc] abort nn::Result=%#x (module %#x, desc %#x, sev %u)\n",
                rv, rv & 0x1ff, (rv >> 9) & 0x1fff, rv >> 31);
      }
      { uint64_t fp = c->x[29];
        for (int i = 0; i < 8 && fp && fp + 16 <= nx_mem_size; i++) {
          uint64_t prev, ret;
          memcpy(&prev, nx_mem + fp, 8); memcpy(&ret, nx_mem + fp + 8, 8);
          uint32_t w8 = 0, w0 = 0, w10 = 0, w18 = 0;
          if (fp >= 8 && fp + 0x18 <= nx_mem_size) {
            memcpy(&w8,  nx_mem + fp - 8, 4);
            memcpy(&w0,  nx_mem + fp, 4);
            memcpy(&w10, nx_mem + fp + 8, 4);
            memcpy(&w18, nx_mem + fp + 0x10, 4);
          }
          fprintf(stderr, "[svc]   frame[%d] fp=%#llx ret=%#llx stack=%08x %08x %08x %08x\n", i,
                  (unsigned long long)fp, (unsigned long long)ret, w8, w0, w10, w18);
          if (prev <= fp) break;
          fp = prev;
        } }
      /* Record what asserted before dying: a guest thread's stderr is proxied
         through the module worker, and an abort can discard the queued copies.
         g_status survives and the host timer reports it every 2 s. */
      { size_t n = strlen(g_status);
        if (n + 96 < sizeof g_status)
          snprintf(g_status + n, sizeof g_status - n,
                   " BREAK tid=%u reason=%#llx res=%#x pc=%#llx lr=%#llx",
                   nx_host_tid(), (unsigned long long)x0, reason,
                   (unsigned long long)c->pc, (unsigned long long)c->x[30]); }
      if (!(x0 & 0x80000000ull)) {
        /* The console kernel would terminate the process here.  For bring-up,
           contain the failure to the asserting guest thread: the rest of the
           game keeps running, and g_status reports what happened. */
        fprintf(stderr, "[svc] Break: terminating guest tid=%u (contained)\n", nx_host_tid());
        pthread_exit(NULL);
      }
      c->x[0] = 0; break;
    }
    case 0x27: {
      char msg[512];
      guest_str(msg, sizeof msg, x0, x1);
      fprintf(stderr, "[guest] %s\n", msg);
      c->x[0] = 0; break;
    }
    case 0x2c: case 0x2d: { /* Map/UnmapPhysicalMemory over the alias region */
      uint64_t addr = x0, size = x1;
      if (!size || ((addr | size) & 0xFFF)) { c->x[0] = 0xcc01; break; }
      if (addr < NX_ALIAS_BASE || size > NX_ALIAS_SIZE ||
          addr - NX_ALIAS_BASE > NX_ALIAS_SIZE - size) { c->x[0] = 0xdc01; break; }
      unsigned first = (unsigned)((addr - NX_ALIAS_BASE) >> 12), count = (unsigned)(size >> 12);
      if (imm == 0x2d) {
        for (unsigned i = 0; i < count; i++)
          if (g_alias_committed[first + i]) {
            g_alias_committed[first + i] = 0;
            nx_alias_map[first + i] = NX_PAGE_UNMAPPED;
          }
        c->x[0] = 0; break;
      }
      uint64_t scratch = nx_mem_size > GUEST_ALIAS_SCRATCH ? nx_mem_size - GUEST_ALIAS_SCRATCH : 0;
      unsigned fresh = 0;
      for (unsigned i = 0; i < count; i++) if (!g_alias_committed[first + i]) fresh++;
      if ((uint64_t)fresh * 0x1000 > scratch - g_alias_scratch_next) {
        c->x[0] = 0x10801; break; /* LimitReached */
      }
      for (unsigned i = 0; i < count; i++) {
        if (g_alias_committed[first + i]) continue;
        uint32_t phys = (uint32_t)(GUEST_ALIAS_SCRATCH + g_alias_scratch_next);
        g_alias_scratch_next += 0x1000;
        nx_alias_map[first + i] = phys;
        g_alias_committed[first + i] = 1;
      }
      c->x[0] = 0; break;
    }
    case 0x29: {                        /* GetInfo(out, id, handle) */
      uint64_t value = 0;
      switch ((unsigned)x1) {
        case 0: value = NX_CORE_ALLOWED_MASK; break;
        case 1: value = 0x0ffffffff0000000ull; break;
        case 2: value = NX_ALIAS_BASE; break;                 /* AliasRegionAddress */
        case 3: value = NX_ALIAS_SIZE; break;                 /* AliasRegionSize */
        case 4: value = GUEST_HEAP_BASE; break;
        case 5: value = GUEST_HEAP_END - GUEST_HEAP_BASE; break;
        case 6: value = GUEST_HEAP_END; break;                /* TotalMemorySize (pool) */
        case 7: value = g_heap_size; break;                   /* UsedMemorySize */
        case 8: case 10: value = 0; break;
        case 11: value = 0x123456789abcdef0ull; break;
        case 12: value = 0x1000; break;                       /* AslrRegionAddress */
        case 13: value = GUEST_MODULES_BASE - 0x1000; break;  /* AslrRegionSize */
        case 14: value = GUEST_STACK_REGION; break;           /* StackRegionAddress */
        case 15: value = GUEST_STACK_REGION_SIZE; break;      /* StackRegionSize */
        case 16: value = 0x2000000ull; break;                 /* SystemResourceSizeTotal */
        case 17: value = 0x4000; break;                       /* SystemResourceSizeUsed */
        case 18: value = 0x01007EF00011E000ull; break;
        case 20: value = GUEST_EXC_CTX; break;                /* UserExceptionContextAddress */
        case 21: value = GUEST_HEAP_END; break;               /* TotalNonSystemMemorySize */
        case 22: value = g_heap_size; break;                  /* UsedNonSystemMemorySize */
        case 23: value = 1; break;
        case 25: case 26: case 27: case 28: case 29: case 30: case 31: case 32:
          value = 0; break;
        case 33: value = 0x1000; break;
        default: value = 0; break;
      }
      {
        static unsigned gcnt;
        if (gcnt++ < 0)
          fprintf(stderr, "[svc] GetInfo id=%llu -> %#llx pc=%#llx\n",
                  (unsigned long long)x1, (unsigned long long)value, (unsigned long long)c->pc);
      }
      c->x[0] = 0; c->x[1] = value; break;
    }
    case 0x2a: case 0x2b: case 0x36: c->x[0] = 0; break;
    case 0x34: { /* WaitForAddress(addr, type, value, timeout) */
      int hot = (x0 == 0x1ae077a0ull || x0 == 0x1ae07770ull);
      if (c->x[30] == 0x4324fbcull) {
        static unsigned wf; uint32_t wv = 0xdeadbeef;
        if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
        if (wf++ < 200)
          fprintf(stderr, "[wf2] addr=%#llx type=%llu val=%#llx word=%#x to=%#llx tid=%u\n",
                  (unsigned long long)x0, (unsigned long long)x1,
                  (unsigned long long)x2, wv, (unsigned long long)x3, nx_host_tid());
      }
      { static unsigned wa, was; if (hot ? (was++ < 2000) : (wa++ < 200)) {
          uint32_t wv = 0xdeadbeef;
          if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
          fprintf(stderr, "[wa]%s tid=%u addr=%#llx type=%llu val=%#llx word=%#x to=%#llx pc=%#llx\n",
                  hot ? "*" : "", nx_host_tid(), (unsigned long long)x0,
                  (unsigned long long)x1, (unsigned long long)x2, wv,
                  (unsigned long long)x3, (unsigned long long)c->pc);
        } }
      c->x[0] = svc_wait_address(c, x0, (uint32_t)x1, (uint32_t)x2, x3);
      { static unsigned wr; if (hot && wr++ < 2000)
          fprintf(stderr, "[war]* tid=%u addr=%#llx res=%#llx\n", nx_host_tid(),
                  (unsigned long long)x0, (unsigned long long)c->x[0]); }
      break;
    }
    case 0x35: { /* SignalToAddress(addr, type, value, count) */
      { static unsigned se; /* TEMP DEBUG: signals to scene/job events */
        if (x0 >= 0xa0000000ull && x0 < 0xb0000000ull && se++ < 200) {
          uint32_t wv = 0xdeadbeef;
          if (x0 + 4 <= nx_mem_size) memcpy(&wv, nx_mem + nx_g2p(x0, 4, c->pc), 4);
          fprintf(stderr, "[sig] addr=%#llx type=%u val=%u count=%d word=%#x lr=%#llx tid=%u\n",
                  (unsigned long long)x0, (unsigned)x1, (unsigned)x2, (int32_t)x3,
                  wv, (unsigned long long)c->x[30], nx_host_tid());
        }
      }
      int hot = (x0 == 0x1ae077a0ull || x0 == 0x1ae07770ull);
      uint32_t before = 0xdeadbeef;
      if (x0 + 4 <= nx_mem_size) memcpy(&before, nx_mem + nx_g2p(x0, 4, c->pc), 4);
      c->x[0] = svc_signal_address(c, x0, (uint32_t)x1, (uint32_t)x2, (int32_t)x3);
      { static unsigned js;
        extern uint64_t g_jw_ev[16]; extern int g_jw_n;
        for (int i = 0; i < g_jw_n; i++)
          if (g_jw_ev[i] == x0 && js++ < 32)
            fprintf(stderr, "[js] tid=%u addr=%#llx type=%llu val=%#llx cnt=%d res=%#llx pc=%#llx\n",
                    nx_host_tid(), (unsigned long long)x0, (unsigned long long)x1,
                    (unsigned long long)x2, (int32_t)x3,
                    (unsigned long long)c->x[0], (unsigned long long)c->pc);
      }
      { static unsigned sa, sas;
        if (hot ? (sas++ < 2000) : (sa++ < 200)) {
          uint32_t after = 0xdeadbeef;
          if (x0 + 4 <= nx_mem_size) memcpy(&after, nx_mem + nx_g2p(x0, 4, c->pc), 4);
          fprintf(stderr, "[sa]%s tid=%u addr=%#llx type=%llu val=%#llx cnt=%d %#x->%#x res=%#llx pc=%#llx\n",
                  hot ? "*" : "", nx_host_tid(), (unsigned long long)x0,
                  (unsigned long long)x1, (unsigned long long)x2, (int32_t)x3,
                  before, after, (unsigned long long)c->x[0],
                  (unsigned long long)c->pc);
        } }
      break;
    }
    default: {
      /* Report each unmodelled syscall once: a silent success hides waits. */
      static uint8_t unk[0x100];
      static unsigned uc;
      if (imm < 0x100 && !unk[imm]) {
        unk[imm] = 1;
        if (uc++ < 40)
          fprintf(stderr, "[svc] unimplemented #%#x x0=%#llx x1=%#llx x2=%#llx x3=%#llx pc=%#llx\n",
                  imm, (unsigned long long)x0, (unsigned long long)x1,
                  (unsigned long long)x2, (unsigned long long)x3,
                  (unsigned long long)c->pc);
      }
      c->x[0] = 0; break;
    }
  }
}

__attribute__((weak)) void nx_break(Ctx *c, uint32_t imm) {
  fprintf(stderr, "[brk] #%u pc=%#llx\n", imm, (unsigned long long)c->pc);
  abort();
}

static void append(const char *s) {
  size_t n = strlen(g_status);
  if (n + strlen(s) + 1 < sizeof g_status) strcat(g_status, s);
}

/* TEMP DEBUG (exp=15): 10 Hz wake ticker for the loader worker's command
   queue, emulating the missing periodic pattern tick. */
static volatile int nx_exp15_run;
static int nx_exp15_started;
static void *exp15_main(void *p) {
  (void)p;
  while (nx_exp15_run) {
    extern uint64_t nx_w_fun;
    uint64_t f = nx_w_fun;
    if (f) {
      uint64_t q = f + 0x38ull;
      if (q + 0x48ull <= nx_mem_size) {
        uint64_t arr = *(uint64_t *)(nx_mem + q + 0x20ull);
        uint32_t cap = *(uint32_t *)(nx_mem + q + 0x28ull);
        uint32_t cnt = __atomic_load_n((uint32_t *)(nx_mem + q + 0x2cull), __ATOMIC_ACQUIRE);
        if (arr && cap && cnt < cap && arr + (uint64_t)cap * 8ull <= nx_mem_size) {
          uint32_t head = *(uint32_t *)(nx_mem + q + 0x30ull);
          uint32_t idx = (head + cnt) % cap;
          *(uint64_t *)(nx_mem + arr + (uint64_t)idx * 8ull) = 1;
          __atomic_store_n((uint32_t *)(nx_mem + q + 0x2cull), cnt + 1, __ATOMIC_RELEASE);
          svc_signal_key(NULL, q + 0x40ull, -1);
        }
      }
    }
    struct timespec ts;
    ts.tv_sec = 0; ts.tv_nsec = 100000000L;
    nanosleep(&ts, NULL);
  }
  return NULL;
}

static void *watchdog_main(void *arg) {
  (void)arg;
  unsigned stall = 0, dumps = 0;
  for (;;) {
    usleep(3000000);
    uint32_t st = 0, d40 = 0;
    uint64_t scene = 0;
    if (0x3c9f42cull <= nx_mem_size) st = *(volatile uint32_t *)(nx_mem + 0x3c9f420ull);
    if (0x3c9f328ull <= nx_mem_size) scene = *(uint64_t *)(nx_mem + 0x3c9f320ull);
    if (scene && scene + 0x8d8ull <= nx_mem_size) {
      uint64_t d8 = *(uint64_t *)(nx_mem + scene + 0x8d0ull);
      if (d8 && d8 + 0x44ull <= nx_mem_size)
        d40 = *(volatile uint32_t *)(nx_mem + d8 + 0x40ull);
    }
    { extern uint32_t nx_nvn_draw_count(void), nx_nvn_presents(void), nx_nvn_clears(void);
      extern unsigned long nx_wb_state_n; /* A17: load-task state write-backs */
      extern unsigned long nx_excl_null_n; /* C3: null-page exclusive stores */
      uint32_t s438 = 0xffffffffu, s8c9 = 0xffffffffu;
      if (0x3c9f43cull <= nx_mem_size) s438 = *(uint32_t *)(nx_mem + 0x3c9f438ull);
      if (scene && scene + 0x8caull <= nx_mem_size) s8c9 = *(uint8_t *)(nx_mem + scene + 0x8c9ull);
      uint32_t w0=0,w1=0,w2=0,w3=0,w4=0,w5=0,w6=0,w7=0;
      if (0x3c9f320ull <= nx_mem_size) {
        const uint32_t *lb = (const uint32_t *)(nx_mem + 0x3c9f300ull);
        w0=lb[0]; w1=lb[1]; w2=lb[2]; w3=lb[3]; w4=lb[4]; w5=lb[5]; w6=lb[6]; w7=lb[7];
      }
      uint64_t itm0 = 0; uint32_t itm24 = 0, itm2c = 0;
      if (0xaaba4370ull + 0x30 <= nx_mem_size) {
        itm0 = *(uint64_t *)(nx_mem + 0xaaba4370ull);
        itm24 = *(uint32_t *)(nx_mem + 0xaaba4370ull + 0x24ull);
        itm2c = *(uint32_t *)(nx_mem + 0xaaba4370ull + 0x2cull);
      }
      uint64_t ldr = 0; uint32_t l9c = 0xffffffffu;
      if (0x1131b520ull + 0x210 <= nx_mem_size) {
        ldr = *(uint64_t *)(nx_mem + 0x1131b520ull + 0x208ull);
        if (ldr && ldr + 0xa0 <= nx_mem_size) l9c = *(uint32_t *)(nx_mem + ldr + 0x9cull);
      }
      if (ldr && ldr + 0xa0ull <= nx_mem_size && nx_w_ev != ldr + 0x98ull) {
        nx_w_ev = ldr + 0x98ull; nx_w_evn = 0;
        static unsigned lod;
        fprintf(stderr, "[ldr] watch status %#llx (initial %u/%u)\n",
                (unsigned long long)(ldr + 0x98ull),
                *(uint32_t *)(nx_mem + ldr + 0x98ull), l9c);
        if (lod++ < 2) {
          fprintf(stderr, "[ldr] obj=%#llx:", (unsigned long long)ldr);
          for (int i = 0; i < 40; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + ldr + (uint64_t)i * 8)));
          fputc('\n', stderr);
          uint64_t sub = *(uint64_t *)(nx_mem + ldr + 0x10ull);
          uint64_t sub8 = *(uint64_t *)(nx_mem + ldr + 8ull);
          if (sub8 && sub8 + 0x60 <= nx_mem_size) {
            fprintf(stderr, "[ldr] sub+8=%#llx:", (unsigned long long)sub8);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + sub8 + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
          if (sub && sub + 0x60 <= nx_mem_size) {
            fprintf(stderr, "[ldr] sub+10=%#llx:", (unsigned long long)sub);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + sub + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
        }
      }
      {
        uint64_t go = *(uint64_t *)(nx_mem + 0x3cc4a40ull);
        if (go && go + 0xd4ull <= nx_mem_size && nx_w_gate != go + 0xd0ull) {
          nx_w_gate = go + 0xd0ull; nx_w_gaten = 0;
          nx_w_tgs = go + 0xc0ull; nx_w_tgsn = 0;
          fprintf(stderr, "[gat] watch %#llx initial=%u\n",
                  (unsigned long long)nx_w_gate,
                  *(uint32_t *)(nx_mem + go + 0xd0ull));
          fprintf(stderr, "[gat] tile obj=%#llx fields:", (unsigned long long)go);
          for (int i = 0; i < 12; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + go + (uint64_t)i * 8)));
          fputc('\n', stderr);
        }
      }
      uint32_t t0=0,t1=0,t2=0,t3=0,t4_=0,t5=0;
      if (ldr && ldr + 0x18ull <= nx_mem_size) {
        uint64_t tsx = *(uint64_t *)(nx_mem + ldr + 0x10ull);
        if (tsx && tsx + 0x40ull <= nx_mem_size) {
          const uint32_t *tw = (const uint32_t *)(nx_mem + tsx + 0x18ull);
          t0=tw[0]; t1=tw[1]; t2=tw[2]; t3=tw[3]; t4_=tw[4]; t5=tw[5];
        }
      }
      uint64_t gsm = 0, gbe0 = 0, gA = 0, gAvt = 0, gA384 = 0, smgr = 0;
      uint32_t g178 = 0xffffffffu, sm60 = 0xffffffffu, sm8c9 = 0xffffffffu,
               sm1a59 = 0xffffffffu;
      if (0x3cc5000ull + 4072ull + 8 <= nx_mem_size) {
        gsm = *(uint64_t *)(nx_mem + 0x3cc5000ull + 4072ull);
        if (gsm && gsm + 0xbe8ull <= nx_mem_size) {
          gbe0 = *(uint64_t *)(nx_mem + gsm + 0xbe0ull);
          if (gbe0 && gbe0 + 8 <= nx_mem_size) {
            gA = *(uint64_t *)(nx_mem + gbe0);
            if (gA && gA + 0x188ull <= nx_mem_size) {
              gAvt = *(uint64_t *)(nx_mem + gA);
              g178 = *(uint32_t *)(nx_mem + gA + 0x178ull);
              gA384 = *(uint64_t *)(nx_mem + gA + 0x180ull);
            }
          }
        }
      }
      if (0x3ca5000ull + 464ull + 8 <= nx_mem_size) {
        smgr = *(uint64_t *)(nx_mem + 0x3ca5000ull + 464ull);
        if (smgr && smgr + 0x1a5cull <= nx_mem_size) {
          sm60 = *(uint32_t *)(nx_mem + smgr + 60ull);
          sm8c9 = *(uint32_t *)(nx_mem + smgr + 0x8c9ull);
          sm1a59 = *(uint8_t *)(nx_mem + smgr + 0x1a59ull);
        }
      }
      static unsigned gdump;
      uint64_t warg = 0, wfun = 0, wvt = 0, wlist = 0, jvt = 0, jown = 0;      uint32_t wcnt = 0xffffffffu, jstate = 0xffffffffu;
      for (int i = 0; i < MAX_GT; i++) {
        uint64_t a = gthreads[i].used ? gthreads[i].arg : 0;
        if (!a || a + 0x350ull > nx_mem_size) continue;
        if (*(uint64_t *)(nx_mem + a + 0x348ull) == 0x3bceae8ull) { warg = a; break; }
      }
      if (warg) {
        wfun = *(uint64_t *)(nx_mem + warg + 0x60ull);
        if (wfun && nx_w_fun != wfun) { nx_w_fun = wfun; nx_w_funn = 0; }
        {
          uint64_t jo = *(uint64_t *)(nx_mem + warg + 0x348ull + 0x20ull);
          if (jo && nx_w_req != jo) { nx_w_req = jo; nx_w_reqn = 0; }
        }
        if (wfun && wfun + 0x110ull <= nx_mem_size) {
          uint64_t lh = *(uint64_t *)(nx_mem + wfun + 0x108ull);
          if (lh > 8 && lh + 0x48ull <= nx_mem_size) {
            uint64_t base = lh - 8ull;
            if (nx_w_node != base) {
              uint64_t pv = *(uint64_t *)(nx_mem + lh + 8ull);
              nx_w_node = base; nx_w_noden = 0;
              nx_w_node2 = (pv > 8 && pv + 0x48ull <= nx_mem_size) ? pv - 8ull : 0;
              nx_w_node2n = 0;
              fprintf(stderr, "[nd] watch A=%#llx vt=%#llx f28=%#llx f40=%#llx B=%#llx vtB=%#llx\n",
                      (unsigned long long)base, (unsigned long long)(*(uint64_t *)(nx_mem + base)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + base + 0x28ull)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + base + 0x40ull)),
                      (unsigned long long)nx_w_node2,
                      nx_w_node2 ? (unsigned long long)(*(uint64_t *)(nx_mem + nx_w_node2)) : 0ull);
            }
          }
        }
        jvt = *(uint64_t *)(nx_mem + warg + 0x348ull);
        jstate = *(uint32_t *)(nx_mem + warg + 0x348ull + 0x18ull);
        jown = *(uint64_t *)(nx_mem + warg + 0x348ull + 0x20ull);
        if (wfun && wfun + 0x160ull <= nx_mem_size) {
          wvt = *(uint64_t *)(nx_mem + wfun);
          wlist = *(uint64_t *)(nx_mem + wfun + 0x148ull);
          wcnt = *(uint32_t *)(nx_mem + wfun + 0x158ull);
        }
      }
      uint64_t wentry = 0;
      if (warg) {
        uint64_t stk = *(uint64_t *)(nx_mem + warg + 0x50ull);
        uint64_t ssz = *(uint64_t *)(nx_mem + warg + 0x58ull);
        uint64_t top = stk + ssz;
        if (top > 32 && top <= nx_mem_size) wentry = *(uint64_t *)(nx_mem + top - 32);
      }
      { /* TEMP DEBUG (exp=19): feed the scene loader task queue one command at
           stage 11 and wake its waiting thread; watch the completion delegate. */
        static int exp19_done;
        { extern int nx_experiments_on;
        if (nx_experiments_on == 19 && st == 11 && !exp19_done && 0x3c9f320ull <= nx_mem_size) {
          uint64_t sc = *(uint64_t *)(nx_mem + 0x3c9f320ull);
          uint64_t d8 = (sc && sc + 0x8d8ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + sc + 0x8d0ull) : 0;
          uint64_t tsk = (d8 && d8 + 0x30ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + d8 + 0x28ull) : 0;
          if (tsk && tsk + 0x48ull <= nx_mem_size) {
            uint64_t q = tsk + 0x38ull;
            uint64_t arr = *(uint64_t *)(nx_mem + q + 0x20ull);
            uint32_t cap = *(uint32_t *)(nx_mem + q + 0x28ull);
            uint32_t cnt = __atomic_load_n((uint32_t *)(nx_mem + q + 0x2cull), __ATOMIC_ACQUIRE);
            uint32_t head = *(uint32_t *)(nx_mem + q + 0x30ull);
            exp19_done = 1;
            fprintf(stderr, "[exp19] tsk=%#llx q=%#llx arr=%#llx cap=%u cnt=%u head=%u\n",
                    (unsigned long long)tsk, (unsigned long long)q,
                    (unsigned long long)arr, cap, cnt, head);
            if (arr && cap && cnt < cap && arr + (uint64_t)cap * 8ull <= nx_mem_size) {
              uint32_t idx = (head + cnt) % cap;
              *(uint64_t *)(nx_mem + arr + (uint64_t)idx * 8ull) = 4;
              __atomic_store_n((uint32_t *)(nx_mem + q + 0x2cull), cnt + 1, __ATOMIC_RELEASE);
              svc_signal_key(NULL, q + 0x40ull, -1);
              fprintf(stderr, "[exp19] enqueued item=4 idx=%u signalled %#llx\n",
                      idx, (unsigned long long)(q + 0x40ull));
            }
          }
        }
        }
      }
      { /* TEMP DEBUG: manager completion queues at mg+0x160 (pushed by
           0x2c9f310 as [entry+0x10]/[entry+0x14] head-tail over a ring at
           [entry+8]; entry = q + 0x68 + idx*0x18). */
        static unsigned mgq;
        if (st == 11 && (mgq++ & 15) == 0 && 0x3d20f28ull + 8 <= nx_mem_size) {
          uint64_t mg = *(uint64_t *)(nx_mem + 0x3d20f28ull);
          uint64_t q = (mg && mg + 0x168ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + mg + 0x160ull) : 0;
          fprintf(stderr, "[mgq] mg=%#llx q=%#llx", (unsigned long long)mg, (unsigned long long)q);
          if (q && q + 0xa0ull <= nx_mem_size) {
            fprintf(stderr, " q0=%#llx q8=%#llx",
                    (unsigned long long)(*(uint64_t *)(nx_mem + q)),
                    (unsigned long long)(*(uint64_t *)(nx_mem + q + 8)));
            for (int k = 0; k < 2; k++) {
              uint64_t e = q + 0x68ull + (uint64_t)k * 0x18ull;
              if (e + 0x18ull <= nx_mem_size) {
                uint32_t cap = *(uint32_t *)(nx_mem + e);
                uint64_t buf = *(uint64_t *)(nx_mem + e + 8);
                uint32_t head = *(uint32_t *)(nx_mem + e + 0x10);
                uint32_t tail = *(uint32_t *)(nx_mem + e + 0x14);
                fprintf(stderr, " | q%d cap=%u buf=%#llx h=%u t=%u", k, cap,
                        (unsigned long long)buf, head, tail);
                if (buf && tail != head && buf + (uint64_t)cap * 8ull <= nx_mem_size) {
                  uint32_t i0 = tail & (cap - 1);
                  fprintf(stderr, " e=%#llx", (unsigned long long)(*(uint64_t *)(nx_mem + buf + (uint64_t)i0 * 8ull)));
                }
              }
            }
          }
          fputc('\n', stderr);
        }
      }
      { /* TEMP DEBUG: stage-11 loader manager object dump (0x3d20f28). */
        static unsigned mgro;
        if (st == 11 && !mgro && 0x3d20f28ull + 8 <= nx_mem_size) {
          uint64_t mg = *(uint64_t *)(nx_mem + 0x3d20f28ull);
          if (mg && mg + 0xb8ull <= nx_mem_size) {
            mgro = 1;
            fprintf(stderr, "[mgro] obj=%#llx vt=%#llx:", (unsigned long long)mg,
                    (unsigned long long)(*(uint64_t *)(nx_mem + mg)));
            for (int i = 1; i < 22; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + mg + (uint64_t)i * 8)));
            fputc('\n', stderr);
            for (int k = 0; k < 2; k++) {
              uint64_t o = *(uint64_t *)(nx_mem + mg + (k ? 0x40ull : 0x38ull));
              if (o && o + 0x60ull <= nx_mem_size) {
                fprintf(stderr, "[mgro] c%d %#llx:", k, (unsigned long long)o);
                for (int i = 0; i < 12; i++)
                  fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + o + (uint64_t)i * 8)));
                fputc('\n', stderr);
              }
            }
          }
        }
      }
      { /* TEMP DEBUG: stage-11 loader (d800) object dump. */
        static unsigned d8o;
        if (st == 11 && !d8o && 0x3c9f320ull <= nx_mem_size) {
          uint64_t sc = *(uint64_t *)(nx_mem + 0x3c9f320ull);
          uint64_t d8 = (sc && sc + 0x8d8ull <= nx_mem_size) ? *(uint64_t *)(nx_mem + sc + 0x8d0ull) : 0;
          if (d8 && d8 + 0x88ull <= nx_mem_size) {
            d8o = 1;
            fprintf(stderr, "[d8o] obj=%#llx:", (unsigned long long)d8);
            for (int i = 0; i < 17; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + d8 + (uint64_t)i * 8)));
            fputc('\n', stderr);
            uint64_t dlg = *(uint64_t *)(nx_mem + d8 + 0x10ull);
            if (dlg && dlg + 0x28ull <= nx_mem_size) {
              fprintf(stderr, "[d8o] delg%#llx:", (unsigned long long)dlg);
              for (int i = 0; i < 5; i++)
                fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + dlg + (uint64_t)i * 8)));
              fputc('\n', stderr);
            }
            uint64_t tsk = *(uint64_t *)(nx_mem + d8 + 0x28ull);
            if (tsk && tsk + 0x60ull <= nx_mem_size) {
              fprintf(stderr, "[d8o] task%#llx:", (unsigned long long)tsk);
              for (int i = 0; i < 12; i++)
                fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + tsk + (uint64_t)i * 8)));
              fputc('\n', stderr);
              if (tsk + 0xe0ull <= nx_mem_size) {
                fprintf(stderr, "[d8o] taskc0:");
                for (int i = 0; i < 8; i++)
                  fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + tsk + 0xc0ull + (uint64_t)i * 8)));
                fputc('\n', stderr);
              }
            }
            uint64_t q = (tsk && tsk + 0x48ull <= nx_mem_size) ? tsk + 0x38ull : 0;            if (q && q + 0x48ull <= nx_mem_size) {
              fprintf(stderr, "[d8o] tq%#llx c8=%#llx d4=%#x arr=%#llx cap=%u cnt=%u head=%u mtx=%#llx cond=%#llx\n",
                      (unsigned long long)q,
                      (unsigned long long)(tsk && tsk + 0xd0ull <= nx_mem_size ? *(uint64_t *)(nx_mem + tsk + 0xc8ull) : 0),
                      tsk && tsk + 0xd8ull <= nx_mem_size ? *(uint32_t *)(nx_mem + tsk + 0xd4ull) : 0xffffffffu,
                      (unsigned long long)(*(uint64_t *)(nx_mem + q + 0x20ull)),
                      *(uint32_t *)(nx_mem + q + 0x28ull),
                      *(uint32_t *)(nx_mem + q + 0x2cull),
                      *(uint32_t *)(nx_mem + q + 0x30ull),
                      (unsigned long long)(*(uint64_t *)(nx_mem + q + 0x38ull)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + q + 0x40ull)));
            }
          }
        }
      }
      { /* TEMP DEBUG: stage-11 child-job / sub-object state sampler. */
        static unsigned c11;
        if (st == 11 && (c11++ & 3) == 0 && 0x3cbf658ull + 8 <= nx_mem_size) {
          uint64_t reg = *(uint64_t *)(nx_mem + 0x3cbf658ull);
          if (reg && reg + 0x1a0 <= nx_mem_size) {
            uint64_t arr = *(uint64_t *)(nx_mem + reg + 0x190ull);
            uint32_t n = *(uint32_t *)(nx_mem + reg + 0x188ull);
            uint64_t ch = (arr && n > 1 && arr + 16 <= nx_mem_size) ? *(uint64_t *)(nx_mem + arr + 8) : 0;
            uint64_t sub = (ch && ch + 0x40 <= nx_mem_size) ? *(uint64_t *)(nx_mem + ch + 0x20ull) : 0;
            uint32_t b17c = (ch && ch + 0x180 <= nx_mem_size) ? *(uint8_t *)(nx_mem + ch + 0x17cull) : 0xffffffffu;
            uint32_t b17d = (ch && ch + 0x180 <= nx_mem_size) ? *(uint8_t *)(nx_mem + ch + 0x17dull) : 0xffffffffu;
            uint32_t sb17d = (sub && sub + 0x180 <= nx_mem_size) ? *(uint8_t *)(nx_mem + sub + 0x17dull) : 0xffffffffu;
            uint64_t svt = sub ? *(uint64_t *)(nx_mem + sub) : 0;
            fprintf(stderr, "[c11] n=%u ch=%#llx b17c=%#x b17d=%#x sub=%#llx svt=%#llx sb17d=%#x\n",
                    n, (unsigned long long)ch, b17c, b17d,
                    (unsigned long long)sub, (unsigned long long)svt, sb17d);
          }
        }
      }
      { /* TEMP DEBUG (exp=15): start the 10 Hz pattern ticker. */
        extern int nx_experiments_on;
        if ((nx_experiments_on == 15 || nx_experiments_on == 17 || nx_experiments_on == 19 || nx_experiments_on == 20 || nx_experiments_on == 23 || nx_experiments_on == 24 || nx_experiments_on == 25 || nx_experiments_on == 26) && wfun && !nx_exp15_started) {
          nx_exp15_started = 1;
          nx_exp15_run = 1;
          pthread_t t;
          if (pthread_create(&t, NULL, exp15_main, NULL) != 0) nx_exp15_run = 0;
          fprintf(stderr, "[exp15] ticker started (10 Hz)\n");
        }
      }
      { /* TEMP DEBUG (exp=13): drive the loader worker's command queue with a
           burst of wake messages while the flow is parked in state 4, to test
           whether periodic polling advances the command-node timer. */
        static int exp13_done;
        { extern int nx_experiments_on;
        if (nx_experiments_on == 13 && st == 4 && wfun && nx_w_node && !exp13_done) {
          exp13_done = 1;
          uint64_t q = wfun + 0x38ull;
          if (q + 0x48ull <= nx_mem_size) {
            uint64_t arr = *(uint64_t *)(nx_mem + q + 0x20ull);
            uint32_t cap = *(uint32_t *)(nx_mem + q + 0x28ull);
            int sent = 0;
            fprintf(stderr, "[exp13] start arr=%#llx cap=%u\n",
                    (unsigned long long)arr, cap);
            for (int i = 0; i < 3000 && cap && arr; i++) {
              uint32_t cnt = __atomic_load_n((uint32_t *)(nx_mem + q + 0x2cull),
                                             __ATOMIC_ACQUIRE);
              if (cnt < cap && arr + (uint64_t)cap * 8ull <= nx_mem_size) {
                uint32_t head = *(uint32_t *)(nx_mem + q + 0x30ull);
                uint32_t idx = (head + cnt) % cap;
                *(uint64_t *)(nx_mem + arr + (uint64_t)idx * 8ull) = 1;
                __atomic_store_n((uint32_t *)(nx_mem + q + 0x2cull), cnt + 1,
                                 __ATOMIC_RELEASE);
                svc_signal_key(NULL, q + 0x40ull, -1);
                sent++;
              }
              if ((i % 200) == 199) {
                float f40 = *(float *)(nx_mem + nx_w_node + 0x40ull);
                float f50 = *(float *)(nx_mem + nx_w_node + 0x50ull);
                uint8_t b4d = *(uint8_t *)(nx_mem + nx_w_node + 0x4dull);
                fprintf(stderr, "[exp13] i=%d sent=%d f40=%g f50=%g b4d=%u\n",
                        i + 1, sent, (double)f40, (double)f50, (unsigned)b4d);
              }
              usleep(500);
            }
            fprintf(stderr, "[exp13] done sent=%d\n", sent);
          }
        }
        }
      }
      { /* TEMP DEBUG (exp=14): simulate the never-called Activate setter on the
           command nodes (byte+0x4d=1, float+0x50=1.0f), then burst wake
           messages so the worker polls and advances the node timer. */
        static int exp14_done;
        { extern int nx_experiments_on;
        if (nx_experiments_on == 14 && st == 4 && wfun && nx_w_node && !exp14_done) {
          exp14_done = 1;
          *(uint8_t *)(nx_mem + nx_w_node + 0x4dull) = 1;
          *(float *)(nx_mem + nx_w_node + 0x50ull) = 1.0f;
          if (nx_w_node2) {
            *(uint8_t *)(nx_mem + nx_w_node2 + 0x4dull) = 1;
            *(float *)(nx_mem + nx_w_node2 + 0x50ull) = 1.0f;
          }
          fprintf(stderr, "[exp14] activated A=%#llx B=%#llx b4d=%u f50=%g\n",
                  (unsigned long long)nx_w_node, (unsigned long long)nx_w_node2,
                  (unsigned)*(uint8_t *)(nx_mem + nx_w_node + 0x4dull),
                  (double)*(float *)(nx_mem + nx_w_node + 0x50ull));
          uint64_t q = wfun + 0x38ull;
          if (q + 0x48ull <= nx_mem_size) {
            uint64_t arr = *(uint64_t *)(nx_mem + q + 0x20ull);
            uint32_t cap = *(uint32_t *)(nx_mem + q + 0x28ull);
            int sent = 0;
            for (int i = 0; i < 6000 && cap && arr; i++) {
              uint32_t cnt = __atomic_load_n((uint32_t *)(nx_mem + q + 0x2cull),
                                             __ATOMIC_ACQUIRE);
              if (cnt < cap && arr + (uint64_t)cap * 8ull <= nx_mem_size) {
                uint32_t head = *(uint32_t *)(nx_mem + q + 0x30ull);
                uint32_t idx = (head + cnt) % cap;
                *(uint64_t *)(nx_mem + arr + (uint64_t)idx * 8ull) = 1;
                __atomic_store_n((uint32_t *)(nx_mem + q + 0x2cull), cnt + 1,
                                 __ATOMIC_RELEASE);
                svc_signal_key(NULL, q + 0x40ull, -1);
                sent++;
              }
              if ((i % 400) == 399) {
                float f40 = *(float *)(nx_mem + nx_w_node + 0x40ull);
                float f50 = *(float *)(nx_mem + nx_w_node + 0x50ull);
                uint8_t b4d = *(uint8_t *)(nx_mem + nx_w_node + 0x4dull);
                float g40 = nx_w_node2 ? *(float *)(nx_mem + nx_w_node2 + 0x40ull) : 0.0f;
                fprintf(stderr, "[exp14] i=%d sent=%d A: f40=%g f50=%g b4d=%u B: f40=%g\n",
                        i + 1, sent, (double)f40, (double)f50, (unsigned)b4d,
                        (double)g40);
              }
              usleep(500);
            }
            fprintf(stderr, "[exp14] done sent=%d\n", sent);
          }
        }
        }
      }
      { /* TEMP DEBUG (exp=12): single wake message to the loader worker queue. */
        static int exp12_done;
        { extern int nx_experiments_on;
        if (nx_experiments_on == 12 && st == 4 && wfun && !exp12_done) {          exp12_done = 1;
          uint64_t q = wfun + 0x38ull;
          if (q + 0x48ull <= nx_mem_size) {
            uint64_t arr = *(uint64_t *)(nx_mem + q + 0x20ull);
            uint32_t cap = *(uint32_t *)(nx_mem + q + 0x28ull);
            uint32_t cnt = *(uint32_t *)(nx_mem + q + 0x2cull);
            uint32_t head = *(uint32_t *)(nx_mem + q + 0x30ull);
            fprintf(stderr, "[exp12] q=%#llx arr=%#llx cap=%u cnt=%u head=%u\n",
                    (unsigned long long)q, (unsigned long long)arr, cap, cnt, head);
            if (arr && cap && cnt < cap && arr + (uint64_t)cap * 8ull <= nx_mem_size) {
              uint32_t idx = (head + cnt) % cap;
              *(uint64_t *)(nx_mem + arr + (uint64_t)idx * 8ull) = 1;
              __atomic_store_n((uint32_t *)(nx_mem + q + 0x2cull), cnt + 1,
                               __ATOMIC_RELEASE);
              svc_signal_key(NULL, q + 0x40ull, -1);
              fprintf(stderr, "[exp12] enqueued item=1 idx=%u signal=%#llx\n",
                      idx, (unsigned long long)(q + 0x40ull));
            }
          }
        }
        }
      }
      if (st == 4 && gdump < 1 && gA) {
        gdump++;
        fprintf(stderr, "[gA] gsm=%#llx be0=%#llx A=%#llx vt=%#llx n178=%u a384=%#llx smgr=%#llx sm60=%u sm8c9=%#x sm1a59=%#x\n",
                (unsigned long long)gsm, (unsigned long long)gbe0,
                (unsigned long long)gA, (unsigned long long)gAvt, g178,
                (unsigned long long)gA384, (unsigned long long)smgr,
                sm60, sm8c9, sm1a59);
        fprintf(stderr, "[wk2] arg=%#llx fun=%#llx vt=%#llx entry=%#llx list=%#llx cnt=%u | job v%s state=%u owner=%#llx\n",
                (unsigned long long)warg, (unsigned long long)wfun,
                (unsigned long long)wvt, (unsigned long long)wentry,
                (unsigned long long)wlist, wcnt,
                jvt == 0x3bceae8ull ? "Job" : "?", jstate,
                (unsigned long long)jown);
        if (0x3cbf658ull + 8ull <= nx_mem_size) {
          uint64_t reg = *(uint64_t *)(nx_mem + 0x3cbf658ull);
          if (reg && reg + 0x1a0ull <= nx_mem_size) {
            fprintf(stderr, "[wk2] reg%#llx vt=%#llx sent=%#llx head=%#llx cnt=%u first=%#llx\n",
                    (unsigned long long)reg,
                    (unsigned long long)(*(uint64_t *)(nx_mem + reg)),
                    (unsigned long long)(*(uint64_t *)(nx_mem + reg + 0x170ull)),
                    (unsigned long long)(*(uint64_t *)(nx_mem + reg + 0x178ull)),
                    *(uint32_t *)(nx_mem + reg + 0x184ull),
                    (unsigned long long)(*(uint64_t *)(nx_mem + reg + 0x178ull) > 8 ?
                      *(uint64_t *)(nx_mem + *(uint64_t *)(nx_mem + reg + 0x178ull) - 8ull) : 0));
            uint32_t acnt = *(uint32_t *)(nx_mem + reg + 0x188ull);
            uint64_t aptr = *(uint64_t *)(nx_mem + reg + 0x190ull);
            fprintf(stderr, "[wk2] arr cnt=%u ptr=%#llx\n", acnt, (unsigned long long)aptr);
            if (aptr && aptr + 8ull <= nx_mem_size && acnt && acnt < 64) {
              uint64_t e0 = *(uint64_t *)(nx_mem + aptr);
              fprintf(stderr, "[wk2] arr0=%#llx", (unsigned long long)e0);
              if (e0 && e0 + 0x40ull <= nx_mem_size) {
                fprintf(stderr, " vt=%#llx:", (unsigned long long)(*(uint64_t *)(nx_mem + e0)));
                for (int i = 1; i < 8; i++)
                  fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + e0 + (uint64_t)i * 8)));
              }
              fputc('\n', stderr);
            }
          }
        }
        if (jown && jown + 0x1a0ull <= nx_mem_size) {
          fprintf(stderr, "[wk2] jf c8=%#llx d4=%#x d8=%#x 10c=%#llx 114=%#x 178=%#llx 17c=%#x 17d=%#x\n",
                  (unsigned long long)(*(uint64_t *)(nx_mem + jown + 0xc8ull)),
                  *(uint32_t *)(nx_mem + jown + 0xd4ull),
                  *(uint32_t *)(nx_mem + jown + 0xd8ull),
                  (unsigned long long)(*(uint64_t *)(nx_mem + jown + 0x10cull)),
                  *(uint32_t *)(nx_mem + jown + 0x114ull),
                  (unsigned long long)(*(uint64_t *)(nx_mem + jown + 0x178ull)),
                  *(uint32_t *)(nx_mem + jown + 0x17cull),
                  *(uint32_t *)(nx_mem + jown + 0x17dull));
        }
        if (wfun && wfun + 0x168ull <= nx_mem_size) {
          fprintf(stderr, "[wk2] thrd%#llx +0x100:", (unsigned long long)wfun);
          for (int i = 0; i < 14; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + wfun + 0x100ull + (uint64_t)i * 8)));
          fputc('\n', stderr);
          uint64_t lh = *(uint64_t *)(nx_mem + wfun + 0x108ull);
          uint64_t se = *(uint64_t *)(nx_mem + wfun + 0x100ull);
          if (lh && lh + 0x40ull <= nx_mem_size) {
            fprintf(stderr, "[wk2] head%#llx:", (unsigned long long)lh);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + lh + (uint64_t)i * 8)));
            fputc('\n', stderr);
            uint64_t hvt = *(uint64_t *)(nx_mem + lh);
            if (hvt && hvt + 0x48ull <= nx_mem_size) {
              fprintf(stderr, "[wk2] headvt%#llx:", (unsigned long long)hvt);
              for (int i = 0; i < 9; i++)
                fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + hvt + (uint64_t)i * 8)));
              fputc('\n', stderr);
            }
            uint64_t ho = *(uint64_t *)(nx_mem + lh + 0x18ull);
            if (ho && ho != jown && ho + 0x130ull <= nx_mem_size) {
              fprintf(stderr, "[wk2] hobj%#llx:", (unsigned long long)ho);
              for (int i = 0; i < 38; i++)
                fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + ho + (uint64_t)i * 8)));
              fputc('\n', stderr);
            }
          }
          if (se && se != lh && se + 0x40ull <= nx_mem_size) {
            fprintf(stderr, "[wk2] sent%#llx:", (unsigned long long)se);
            for (int i = 0; i < 8; i++)
              fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + se + (uint64_t)i * 8)));
            fputc('\n', stderr);
          }
        }
        if (gA + 0x80 <= nx_mem_size) {
          fprintf(stderr, "[gA] fields:");
          for (int i = 0; i < 16; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + gA + (uint64_t)i * 8)));
          fputc('\n', stderr);
        }
        if (gbe0 && gbe0 + 0x40 <= nx_mem_size) {
          fprintf(stderr, "[gA] be0fields:");
          for (int i = 0; i < 8; i++)
            fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + gbe0 + (uint64_t)i * 8)));
          fputc('\n', stderr);
        }
        if (gA384 && gA384 + 16 <= nx_mem_size) {
          uint64_t e0 = *(uint64_t *)(nx_mem + gA384);
          fprintf(stderr, "[gA] arr0=%#llx", (unsigned long long)e0);
          if (e0 && e0 + 16 <= nx_mem_size)
            fprintf(stderr, " e0=[%#llx %#llx]", (unsigned long long)(*(uint64_t *)(nx_mem + e0)),
                    (unsigned long long)(*(uint64_t *)(nx_mem + e0 + 8)));
          fputc('\n', stderr);
        }
      }
      uint32_t f200 = 0xffffffffu;
      if (0x1131b520ull + 0x204 <= nx_mem_size)
        f200 = *(uint8_t *)(nx_mem + 0x1131b520ull + 0x200ull);
      uint32_t gate = 0xffffffffu;
      { uint64_t go = *(uint64_t *)(nx_mem + 0x3cc4a40ull);
        if (go && go + 0xd4 <= nx_mem_size) gate = *(uint32_t *)(nx_mem + go + 0xd0ull); }
      uint32_t md[8] = {0};
      if (0x3ca38f0ull <= nx_mem_size) {
        static const uint64_t mo[8] = {0x3ca3888ull, 0x3ca3898ull, 0x3ca38a0ull, 0x3ca38a8ull,
                                       0x3ca38b0ull, 0x3ca38b8ull, 0x3ca38c0ull, 0x3ca38e0ull};
        for (int i = 0; i < 8; i++) md[i] = *(uint8_t *)(nx_mem + mo[i]);
      }
      { extern int nx_experiments_on;
        static unsigned sc26;
        if (nx_experiments_on == 26 && st == 11 && !sc26) {
          sc26 = 1;
          unsigned hits = 0, cand = 0;
          if (0xb3ea3040ull + 0x48 <= nx_mem_size) {
            fprintf(stderr, "[sobj] vt=%#llx w:",
                    (unsigned long long)(*(uint64_t *)(nx_mem + 0xb3ea3040ull)));
            for (int k = 1; k < 9; k++)
              fprintf(stderr, " %#llx",
                      (unsigned long long)(*(uint64_t *)(nx_mem + 0xb3ea3040ull + (uint64_t)k * 8)));
            fputc('\n', stderr);
          }
          uint64_t lo = 0x3200000ull, hi = nx_mem_size < 0xc000000ull ? nx_mem_size : 0xc000000ull;
          for (uint64_t a = lo; a + 0x170 < hi; a += 8) {
            uint64_t v = *(uint64_t *)(nx_mem + a);
            if (v < 0x3b00000ull || v >= 0x3d66000ull) continue;
            if (v + 0x558ull > nx_mem_size) continue;
            if (*(uint64_t *)(nx_mem + v + 0x550ull) != 0x1e121d0ull) continue;
            cand++;
            if (cand <= 8)
              fprintf(stderr, "[scan] cand %#llx vt=%#llx b168=%#x f170=%#llx f190=%#llx f2a8=%#llx\n",
                      (unsigned long long)a, (unsigned long long)v,
                      (unsigned)(*(uint8_t *)(nx_mem + a + 0x168ull)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + a + 0x170ull)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + a + 0x190ull)),
                      (unsigned long long)(*(uint64_t *)(nx_mem + a + 0x2a8ull)));
            if (((*(uint8_t *)(nx_mem + a + 0x168ull)) & 2)) {
              if (hits < 8)
                fprintf(stderr, "[scan] hit %#llx vt=%#llx b168=%#x\n",
                        (unsigned long long)a, (unsigned long long)v,
                        (unsigned)(*(uint8_t *)(nx_mem + a + 0x168ull)));
              hits++;
            }
          }
          fprintf(stderr, "[scan] done cand=%u hits=%u\n", cand, hits);
        }
      }
      { extern int nx_experiments_on;
        if (nx_experiments_on == 25 && st == 11 && 0x3c9f328ull <= nx_mem_size) {
          uint64_t sv = *(uint64_t *)(nx_mem + 0x3c9f320ull);
          if (sv && sv + 0x169ull <= nx_mem_size) {
            uint8_t b = *(uint8_t *)(nx_mem + sv + 0x168ull);
            if (!(b & 2)) {
              static unsigned e25;
              *(uint8_t *)(nx_mem + sv + 0x168ull) = (uint8_t)(b | 2);
              if (e25++ < 5)
                fprintf(stderr, "[exp25] scene=%#llx b168 %#x -> %#x st=%u\n",
                        (unsigned long long)sv, b, (unsigned)(b | 2), st);
            }
          }
        }
      }
      { static unsigned g42;
        if (0x3c9f430ull <= nx_mem_size && (g42++ & 31) == 0) {
          uint32_t scb = 0, s168 = 0xffffffffu; uint64_t s170 = 0, s190 = 0, s198 = 0, s1a0 = 0, s1a8 = 0;
          uint32_t q200 = 0; uint64_t q208 = 0, q1a8c = 0, q1a8p = 0;
          uint64_t mdf8 = 0;
          if (0x3c9f328ull <= nx_mem_size) {
            uint64_t scv = *(uint64_t *)(nx_mem + 0x3c9f320ull);
            if (scv && scv + 0x198 <= nx_mem_size) {
              s168 = *(uint8_t *)(nx_mem + scv + 0x168ull);
              s170 = *(uint64_t *)(nx_mem + scv + 0x170ull);
              s190 = *(uint64_t *)(nx_mem + scv + 0x190ull);
              s198 = *(uint64_t *)(nx_mem + scv + 0x198ull);
              s1a0 = *(uint64_t *)(nx_mem + scv + 0x1a0ull);
              s1a8 = *(uint64_t *)(nx_mem + scv + 0x1a8ull);
              {
                uint64_t cont = *(uint64_t *)(nx_mem + scv + 0x198ull);
                if (cont && cont + 0x210 <= nx_mem_size) {
                  uint64_t vec = *(uint64_t *)(nx_mem + cont + 0x1a8ull);
                  q200 = *(uint32_t *)(nx_mem + cont + 0x200ull);
                  q208 = *(uint64_t *)(nx_mem + cont + 0x208ull);
                  if (vec && vec + 0x10 <= nx_mem_size) {
                    q1a8c = *(uint64_t *)(nx_mem + vec);
                    q1a8p = *(uint64_t *)(nx_mem + vec + 8);
                  }
                }
              }
              scb = (uint32_t)scv;
            }
          }
          if (0x3d20e00ull <= nx_mem_size) mdf8 = *(uint64_t *)(nx_mem + 0x3d20df8ull);
          fprintf(stderr, "[g42] f428=%#x b42c=%u b42d=%u st=%u tid=%u sc=%#x b168=%#x bit1=%u f170=%#llx f190=%#llx f198=%#llx f1a0=%#llx f1a8=%#llx mdf8=%#llx q200=%#x q208=%#llx q1a8c=%#llx q1a8p=%#llx g2d8=%#llx o168=%#x o170=%#llx o190=%#llx\n",
                  (unsigned)(*(uint32_t *)(nx_mem + 0x3c9f428ull)),
                  (unsigned)(*(uint8_t *)(nx_mem + 0x3c9f42cull)),
                  (unsigned)(*(uint8_t *)(nx_mem + 0x3c9f42dull)),
                  st, nx_host_tid(), scb, s168, (s168 >> 1) & 1,
                  (unsigned long long)s170, (unsigned long long)s190,
                  (unsigned long long)s198, (unsigned long long)s1a0, (unsigned long long)s1a8,
                  (unsigned long long)mdf8, q200, (unsigned long long)q208,
                  (unsigned long long)q1a8c, (unsigned long long)q1a8p,
                  (unsigned long long)(0x3cca2e0ull <= nx_mem_size ? *(uint64_t *)(nx_mem + 0x3cca2d8ull) : 0ull),
                  (unsigned)(0x97821b0ull <= nx_mem_size ? *(uint8_t *)(nx_mem + 0x97821940ull + 0x168ull) : 0xffu),
                  (unsigned long long)(0x97821b0ull <= nx_mem_size ? *(uint64_t *)(nx_mem + 0x97821940ull + 0x170ull) : 0ull),
                  (unsigned long long)(0x97821b0ull <= nx_mem_size ? *(uint64_t *)(nx_mem + 0x97821940ull + 0x190ull) : 0ull));
        }
      }
      fprintf(stderr, "[wd] steps=%llu st=%u d40=%u swb=%lu nx0=%lu s328=%#x s330=%#x req=%#llx f348=%#x s438=%u s8c9=%u f200=%u itm=%#llx itm24=%#x itm2c=%#x ldr=%#llx l9c=%u gate=%u g98=%#x gsm=%#llx gbe0=%#llx gA=%#llx gAvt=%#llx g178=%u smgr=%#llx sm60=%u sm8c9=%#x sm1a59=%#x md=%x,%x,%x,%x,%x,%x,%x,%x w=%x,%x,%x,%x,%x,%x,%x,%x ctx=%x,%x,%x,%x,%x,%x draws=%u presents=%u clears=%u\n",
              (unsigned long long)nx_steps, st, d40, nx_wb_state_n, nx_excl_null_n,
              (unsigned)(0x3c9f32cull <= nx_mem_size ? *(volatile uint32_t *)(nx_mem + 0x3c9f328ull) : 0),
              (unsigned)(0x3c9f334ull <= nx_mem_size ? *(volatile uint32_t *)(nx_mem + 0x3c9f330ull) : 0),
              (unsigned long long)(0x3be6338ull <= nx_mem_size ? *(volatile uint64_t *)(nx_mem + 0x3be6330ull) : 0),
              (unsigned)(0x3c9f349ull <= nx_mem_size ? *(volatile uint8_t *)(nx_mem + 0x3c9f348ull) : 0),
              s438, s8c9, f200,
              (unsigned long long)itm0, itm24, itm2c,
              (unsigned long long)ldr, l9c, gate,
              (unsigned)(0x3c9fd99ull <= nx_mem_size ? *(volatile uint8_t *)(nx_mem + 0x3c9fd98ull) : 0xff),
              (unsigned long long)gsm, (unsigned long long)gbe0,
              (unsigned long long)gA, (unsigned long long)gAvt, g178,
              (unsigned long long)smgr, sm60, sm8c9, sm1a59,
              md[0],md[1],md[2],md[3],md[4],md[5],md[6],md[7],
              w0,w1,w2,w3,w4,w5,w6,w7, t0,t1,t2,t3,t4_,t5,
              nx_nvn_draw_count(), nx_nvn_presents(), nx_nvn_clears()); }
    { extern int nx_experiments_on;
      if ((nx_experiments_on == 15 || nx_experiments_on == 17 || nx_experiments_on == 19 || nx_experiments_on == 20 || nx_experiments_on == 23 || nx_experiments_on == 24 || nx_experiments_on == 25 || nx_experiments_on == 26) && nx_w_node && nx_w_node + 0x58ull <= nx_mem_size) {
        float a40 = *(float *)(nx_mem + nx_w_node + 0x40ull);
        float a50 = *(float *)(nx_mem + nx_w_node + 0x50ull);
        uint8_t a4d = *(uint8_t *)(nx_mem + nx_w_node + 0x4dull);
        float b40 = nx_w_node2 ? *(float *)(nx_mem + nx_w_node2 + 0x40ull) : 0.0f;
        uint8_t b4d = nx_w_node2 ? *(uint8_t *)(nx_mem + nx_w_node2 + 0x4dull) : 0;
        uint32_t f200l = 0xffffffffu;
        if (0x1131b520ull + 0x204ull <= nx_mem_size)
          f200l = *(uint8_t *)(nx_mem + 0x1131b520ull + 0x200ull);
        fprintf(stderr, "[exp15] A f40=%g f50=%g b4d=%u | B f40=%g b4d=%u st=%u d40=%u f200=%u\n",
                (double)a40, (double)a50, (unsigned)a4d, (double)b40, (unsigned)b4d,
                st, d40, f200l);
      } }
    nx_dump_threads();
    if (st >= 10 && d40 == 2) {
      stall++;
      if ((stall == 5 || stall == 20) && dumps < 2) {
        dumps++;
        nx_stall_trace = 1;
        { extern int nx_experiments_on; extern volatile int nx_exp6_done;
          if (nx_experiments_on && !nx_exp6_done) {
            nx_exp6_done = 1;
            uint64_t ev = nx_boot_wait_addr;
            if (ev >= 0xa0000000ull && ev < 0xb0000000ull && ev + 4 <= nx_mem_size) {
              uint32_t *w = (uint32_t *)(nx_mem + nx_g2p(ev, 4, 0));
              uint32_t expect = 1;
              int ok = __atomic_compare_exchange_n(w, &expect, 2, 0,
                                                   __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
              uint64_t phys = (uint64_t)((uint8_t *)w - nx_mem);
              pthread_mutex_lock(&g_arb_m);
              NxArbSlot *as = arb_find(phys);
              int nw = as ? as->waiters : 0;
              if (as && nw > 0) { as->tokens += nw; pthread_cond_broadcast(&g_arb_c); }
              pthread_mutex_unlock(&g_arb_m);
              fprintf(stderr, "[exp7] signal scene event %#llx cas=%d waiters=%d word=%#x\n",
                      (unsigned long long)ev, ok, nw,
                      (unsigned)__atomic_load_n(w, __ATOMIC_RELAXED));
            } else {
              uint64_t sc = *(uint64_t *)(nx_mem + 0x3c9f320ull);
              uint64_t dd = (sc && sc + 0x8d8ull <= nx_mem_size)
                            ? *(uint64_t *)(nx_mem + sc + 0x8d0ull) : 0;
              if (dd && dd + 0x44ull <= nx_mem_size) {
                fprintf(stderr, "[exp6] force load-complete d40 2->6 obj=%#llx\n",
                        (unsigned long long)dd);
                *(volatile uint32_t *)(nx_mem + dd + 0x40ull) = 6;
              }
            }
          }
        }
        fprintf(stderr, "[stall] markers st=%u d40=%u stall=%u bootwait=%#llx word=%#x\n",
                st, d40, stall, (unsigned long long)nx_boot_wait_addr, nx_boot_wait_word);
        { /* watch the stuck job event word and dump its owning job object */
          uint64_t ev = nx_boot_wait_addr;
          if (ev && ev + 8 <= nx_mem_size) {
            nx_w_ev = ev; nx_w_evn = 0;
            uint64_t child = ev - 0x170ull;
            if (child && child + 0x178ull <= nx_mem_size) {
              fprintf(stderr, "[stall] job obj=%#llx ev=%#llx word=%#x:",
                      (unsigned long long)child, (unsigned long long)ev,
                      *(volatile uint32_t *)(nx_mem + ev));
              for (int i = 0; i < 0x178 / 8; i++)
                fprintf(stderr, " %#llx", (unsigned long long)(*(uint64_t *)(nx_mem + child + (uint64_t)i * 8)));
              fputc('\n', stderr);
              fprintf(stderr, "[stall] queue words j+0x70:");
              for (int qi = 0; qi < 24; qi++)
                fprintf(stderr, " %08x", *(uint32_t *)(nx_mem + child + 0x70 + (uint64_t)qi * 4));
              fputc('\n', stderr);
              if (0x1ae076d8ull + 0x40 <= nx_mem_size) {
                fprintf(stderr, "[stall] queue words healthy 0x1ae076d8:");
                for (int qi = 0; qi < 16; qi++)
                  fprintf(stderr, " %08x", *(uint32_t *)(nx_mem + 0x1ae076d8ull + (uint64_t)qi * 4));
                fputc('\n', stderr);
              }
              fprintf(stderr, "[stall] job fields state_d4=%u byte_9c=%u want_c8=%#llx w100=%#x\n",
                      *(uint32_t *)(nx_mem + child + 0xd4),
                      *(uint8_t *)(nx_mem + child + 0x9c),
                      (unsigned long long)(*(uint64_t *)(nx_mem + child + 0xc8)),
                      *(uint32_t *)(nx_mem + child + 0x100));
            }
          }
        }
        { extern const char *nx_loader_stub_name(uint64_t);
          fprintf(stderr, "[stall] stub 3128220=%s 3128c80=%s 3128c90=%s 3128a60=%s\n",
                  nx_loader_stub_name(0x3128220ull), nx_loader_stub_name(0x3128c80ull),
                  nx_loader_stub_name(0x3128c90ull), nx_loader_stub_name(0x3128a60ull));
          if (0x4c0bc40ull <= nx_mem_size) {
            uint64_t a1 = *(uint64_t *)(nx_mem + 0x4c0bc38ull);
            uint64_t a2 = *(uint64_t *)(nx_mem + 0x4c0bc40ull);
            fprintf(stderr, "[stall] sdk imp 0x4c0bc38 -> %#llx (%s) 0x4c0bc40 -> %#llx (%s)\n",
                    (unsigned long long)a1, nx_loader_stub_name(a1),
                    (unsigned long long)a2, nx_loader_stub_name(a2));
          }
        }
        {
          uint64_t slots[3] = {0x3c7f288ull, 0x3c7ed58ull, 0x3c7f290ull};
          for (int si = 0; si < 3; si++) {
            if (slots[si] + 8 <= nx_mem_size) {
              uint64_t v = *(uint64_t *)(nx_mem + slots[si]);
              fprintf(stderr, "[stall] import slot %#llx -> %#llx\n",
                      (unsigned long long)slots[si], (unsigned long long)v);
            }
          }
        }
        nx_dump_stack_of("main", g.sp);
        for (int i = 0; i < MAX_GT; i++) {
          if (!gthreads[i].used || !gthreads[i].started || gthreads[i].finished) continue;
          char tag[24];
          snprintf(tag, sizeof tag, "t%d", i);
          nx_dump_stack_of(tag, gthreads[i].ctx.sp);
        }
        nx_dump_sync_ring();
      }
    } else {
      stall = 0;
    }
    { static unsigned s4;
      if (st == 4 && d40 == 3) {
        if (++s4 == 20) {
          if (0xa06e35d8ull + 8 <= nx_mem_size) { nx_w_ev = 0xa06e35d8ull; nx_w_evn = 0; }
          extern int nx_experiments_on;
          if (nx_experiments_on == 3) {
            uint64_t fl = *(uint64_t *)(nx_mem + 0x1131b520ull + 0x208ull);
            if (fl && fl + 0xa0ull <= nx_mem_size) {
              fprintf(stderr, "[exp9] force loader status %u -> 0 obj=%#llx\n",
                      *(uint32_t *)(nx_mem + fl + 0x9cull), (unsigned long long)fl);
              *(volatile uint32_t *)(nx_mem + fl + 0x9cull) = 0;
            }
          }
          if (nx_experiments_on == 2) {
            uint64_t go = *(uint64_t *)(nx_mem + 0x3cc4a40ull);
            if (go && go + 0xd4 <= nx_mem_size) {
              fprintf(stderr, "[exptb] raise tile gate %u -> 0x400\n",
                      *(uint32_t *)(nx_mem + go + 0xd0ull));
              *(volatile uint32_t *)(nx_mem + go + 0xd0ull) = 0x400;
            }
          }
          fprintf(stderr, "[stall4] state 4 load pending for 60s: dumping threads once\n");
          nx_dump_stack_of("main", g.sp);
          for (int i = 0; i < MAX_GT; i++) {
            if (!gthreads[i].used || !gthreads[i].started || gthreads[i].finished) continue;
            char tag[24];
            snprintf(tag, sizeof tag, "t%d", i);
            nx_dump_stack_of(tag, gthreads[i].ctx.sp);
          }
          nx_dump_sync_ring();
        }
      } else {
        s4 = 0;
      }
    }
    { static unsigned s12;
      if (st >= 12 && d40 == 6) {
        if (++s12 == 10) {
          fprintf(stderr, "[stall12] stage 12 static: dumping threads once\n");
          nx_dump_stack_of("main", g.sp);
          for (int i = 0; i < MAX_GT; i++) {
            if (!gthreads[i].used || !gthreads[i].started || gthreads[i].finished) continue;
            char tag[24];
            snprintf(tag, sizeof tag, "t%d", i);
            nx_dump_stack_of(tag, gthreads[i].ctx.sp);
          }
          nx_dump_sync_ring();
        }
      } else {
        s12 = 0;
      }
    }
    { static unsigned s0;
      /* After the load completes the flow drops to 0 and can sit there for
         minutes; dump what every thread waits on once to see whether a guest
         producer (scene/applet) is missing. */
      if (st == 0 && d40 == 6) {
        if (++s0 == 20) {
          fprintf(stderr, "[stall0] st=0 d40=6 for 60s: dumping threads once\n");
          nx_dump_stack_of("main", g.sp);
          for (int i = 0; i < MAX_GT; i++) {
            if (!gthreads[i].used || !gthreads[i].started || gthreads[i].finished) continue;
            char tag[24];
            snprintf(tag, sizeof tag, "t%d", i);
            nx_dump_stack_of(tag, gthreads[i].ctx.sp);
          }
          nx_dump_threads();
          nx_dump_sync_ring();
        }
      } else {
        s0 = 0;
      }
    }
  }
  return NULL;
}

EMSCRIPTEN_KEEPALIVE
int nx_boot(const char *data_dir) {
  g_status[0] = 0;
  fprintf(stderr, "[boot] data=%s\n", data_dir);
  if (nx_mem_init(3400ull << 20) != 0) { append("memory-init-failed"); return -1; }
  nx_ipc_init();
  nx_romfs_init("/data/romfs-index.bin");
#ifdef __EMSCRIPTEN__
  { pthread_t wd; if (pthread_create(&wd, NULL, watchdog_main, NULL) != 0)
      fprintf(stderr, "[wd] watchdog spawn failed\n"); }
#endif
  int rc = nx_loader_init(data_dir);
  if (rc != 0) { snprintf(g_status, sizeof g_status, "loader-failed:%d", rc); return rc; }
  nx_loader_report();
  snprintf(g_status, sizeof g_status,
           "loaded entry=%#llx cross=%llu unresolved=%llu",
           (unsigned long long)nx_loader.entry_address,
           (unsigned long long)nx_loader.cross,
           (unsigned long long)nx_loader.unresolved);
  memset(&g, 0, sizeof g);
  // Boot owns slot zero, isolated from the guest heap and SDK stack allocator.
  uint64_t tls = nx_guest_tls_reset(nx_mem, nx_mem_size, 0);
  if (!tls) nx_fault(GUEST_TLS, GUEST_TLS_PAGE_SIZE, 0, "boot TLS reservation");
  g.tpidr_el0 = tls;
  g.tpidrro_el0 = tls;
  nx_tls_reset(tls);
  g.sp = 0x09F00000ull;
  g.x[0] = 1;            // main module handle
  g.x[1] = 0;
  g.x[2] = 0x08000000ull;  // loader_ready callback
  g.x[3] = 0x08000010ull;  // module initializers
  g.x[4] = 0x08000020ull;  // module finalizers
  fprintf(stderr, "[boot] entering %s at %#llx sp=%#llx\n",
          nx_loader.entry_symbol, (unsigned long long)nx_loader.entry_address,
          (unsigned long long)g.sp);
  g.nx_next = nx_loader.entry_address; nx_dispatch(&g);
  fprintf(stderr, "[boot] entry returned (unexpected) pc=%#llx x0=%#llx lr=%#llx\n",
          (unsigned long long)g.pc, (unsigned long long)g.x[0], (unsigned long long)g.x[30]);
  append("|entry-returned");
  return 0;
}

EMSCRIPTEN_KEEPALIVE
int nx_boot_default(void) { return nx_boot("/data"); }

static void *boot_thread(void *p) {
  g_boot_pt = pthread_self(); g_boot_pt_set = 1;
  nx_boot((const char *)p);
  g_boot_done = 1;
  return NULL;
}

/* Boot on its own thread so the worker's event loop stays alive and can report
   progress while the guest runs (bring-up boots can take minutes). */
EMSCRIPTEN_KEEPALIVE
int nx_boot_async(void) {
  static const char data[] = "/data";
  g_boot_done = 0;
  pthread_t t;
  return pthread_create(&t, NULL, boot_thread, (void *)data);
}
EMSCRIPTEN_KEEPALIVE
int nx_boot_done_flag(void) { return g_boot_done; }

EMSCRIPTEN_KEEPALIVE
const char *nx_status(void) { return g_status; }

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
uint64_t nx_guest_pc(void) { return g.pc; }
EMSCRIPTEN_KEEPALIVE
void nx_set_x(int i, uint64_t v) { if (i >= 0 && i < 31) g.x[i] = v; }
EMSCRIPTEN_KEEPALIVE
uint64_t nx_get_x(int i) { return (i >= 0 && i < 31) ? g.x[i] : 0; }

EMSCRIPTEN_KEEPALIVE
uint64_t nx_frames(void) { return nx_audren_update_count(); }

EMSCRIPTEN_KEEPALIVE
uint64_t nx_frame_waits(void) { return nx_event_wait_success_count(); }

/* TEMP DEBUG: walk the boot thread's frame-pointer chain; the worker polls it so
   a stalled game loop can be attributed to a call path (addresses are resolved
   offline against runtime-tables). */
EMSCRIPTEN_KEEPALIVE
void nx_guest_bt(void) {
  uint64_t fp = g.x[29];
  fprintf(stderr, "[bt] pc=%#llx lr=%#llx sp=%#llx fp=%#llx x0=%#llx\n",
          (unsigned long long)g.pc, (unsigned long long)g.x[30],
          (unsigned long long)g.sp, (unsigned long long)fp,
          (unsigned long long)g.x[0]);
  for (int i = 0; i < 64; i++) {
    if (fp < 0x1000 || fp + 16 > nx_mem_size) break;
    uint64_t nfp = *(uint64_t *)(nx_mem + fp);
    uint64_t ra = *(uint64_t *)(nx_mem + fp + 8);
    if (ra < 0x1000) break;
    fprintf(stderr, "[bt] #%02d ra=%#llx fp=%#llx\n", i,
            (unsigned long long)ra, (unsigned long long)fp);
    if (nfp <= fp || (nfp & 7) || nfp + 16 > nx_mem_size) break;
    fp = nfp;
  }
}

/* Read-only diagnostic ABI v1: 39 u64 words. Individual register loads do
   not stop guest threads; this is an approximate sample, not a coherent CPU
   checkpoint. Scratch belongs to the calling JS worker and is copied at once. */
EMSCRIPTEN_KEEPALIVE
uint32_t nx_guest_thread_snapshot(uint32_t slot) {
  static uint64_t out[39];
  if (slot >= MAX_GT || !__atomic_load_n(&gthreads[slot].used, __ATOMIC_RELAXED)) return 0;
  GuestThread *t = &gthreads[slot];
  out[0] = 1; out[1] = slot; out[2] = __atomic_load_n(&t->htid, __ATOMIC_RELAXED);
  out[3] = (__atomic_load_n(&t->started, __ATOMIC_RELAXED) ? 1u : 0u) |
           (__atomic_load_n(&t->finished, __ATOMIC_RELAXED) ? 2u : 0u) |
           (__atomic_load_n(&t->waiting, __ATOMIC_RELAXED) ? 4u : 0u);
  out[4] = __atomic_load_n(&t->ctx.pc, __ATOMIC_RELAXED);
  out[5] = __atomic_load_n(&t->ctx.sp, __ATOMIC_RELAXED);
  out[6] = __atomic_load_n(&t->arg, __ATOMIC_RELAXED);
  out[7] = __atomic_load_n(&t->entry, __ATOMIC_RELAXED);
  for (int i = 0; i < 31; i++) out[8+i] = __atomic_load_n(&t->ctx.x[i], __ATOMIC_RELAXED);
  return (uint32_t)(uintptr_t)out;
}

EMSCRIPTEN_KEEPALIVE
void nx_guest_threads(void) { nx_dump_threads(); }
#endif
