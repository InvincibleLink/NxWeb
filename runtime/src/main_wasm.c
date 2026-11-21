// wasm boot entry: guest memory, loader, SVC/HLE stubs, entry into nn::init::Start.
#include "cpu.h"
#include "loader.h"
#include "ipc.h"
#include "romfs.h"
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

static Ctx g;
static char g_status[4096];

/* Guest layout (see docs/botw-1.6.0.md). Modules, thread stacks and the heap are
   identity-mapped; the alias region is page-table backed (nx_alias_map) and is
   what MapPhysicalMemory commits for VAMM/physical-memory heaps. The SDK's
   stack allocator takes its range from svcGetInfo(14/15), so that range is kept
   clear of the module image, the main stack and the TLS page. */
#define GUEST_MODULES_BASE 0x01000000ull
#define GUEST_MODULES_END  0x06000000ull
#define GUEST_STACK_REGION 0x06000000ull
#define GUEST_STACK_REGION_SIZE 0x03F00000ull   /* up to the main stack at 0x09F00000 */
#define GUEST_MAIN_STACK_TOP 0x0A000000ull      /* main thread stack below the heap */
#define GUEST_HEAP_BASE    0x0A000000ull
#define GUEST_HEAP_END     0xCD500000ull
#define GUEST_TLS          0x0E000000ull
#define GUEST_EXC_CTX      0x0E300000ull
/* Physical backing for alias-region pages lives in the unused tail of the arena. */
#define GUEST_ALIAS_SCRATCH GUEST_HEAP_END

#define MAX_STACK_MAPS 256
typedef struct { uint64_t dst, src, size; } StackMap;
static StackMap g_stack_maps[MAX_STACK_MAPS];
static unsigned g_stack_map_count;
static uint8_t g_alias_committed[NX_ALIAS_SIZE >> 12];
static uint64_t g_alias_scratch_next;
static uint64_t g_heap_size;


#define MAX_GT 64
typedef struct {
  int used, started, finished;
  pthread_t pt;
  uint64_t entry, arg, sp;
  Ctx ctx;
} GuestThread;
static GuestThread gthreads[MAX_GT];
static uint64_t g_tls_next = 0x0E001000ull;

static void *guest_thread_main(void *p) {
  GuestThread *t = p;
  memset(&t->ctx, 0, sizeof t->ctx);
  t->ctx.sp = t->sp & ~0xFull;
  t->ctx.x[0] = t->arg;
  uint64_t tls = __atomic_fetch_add(&g_tls_next, 0x1000, __ATOMIC_RELAXED);
  if (tls + 0x1000 < nx_mem_size) memset(nx_mem + tls, 0, 0x1000);
  t->ctx.tpidr_el0 = tls;
  t->ctx.tpidrro_el0 = tls;
  fprintf(stderr, "[gt] start entry=%#llx sp=%#llx arg=%#llx tls=%#llx\n",
          (unsigned long long)t->entry, (unsigned long long)t->sp,
          (unsigned long long)t->arg, (unsigned long long)tls);
  t->ctx.nx_next = t->entry; nx_dispatch(&t->ctx);
  fprintf(stderr, "[gt] thread returned entry=%#llx\n", (unsigned long long)t->entry);
  t->finished = 1;
  return NULL;
}

static int thread_create(uint64_t entry, uint64_t arg, uint64_t sp) {
  sp &= ~0xFull;  /* Horizon aligns the initial SP down from the supplied stack top */
  for (int i = 0; i < MAX_GT; i++) {
    if (!gthreads[i].used) {
      gthreads[i].used = 1; gthreads[i].started = 0; gthreads[i].finished = 0;
      gthreads[i].entry = entry; gthreads[i].arg = arg; gthreads[i].sp = sp;
      return 0x1000 + i;
    }
  }
  return 0;
}
static int thread_start(uint32_t h) {
  int i = (int)(h - 0x1000);
  if (i < 0 || i >= MAX_GT || !gthreads[i].used) return -1;
  if (gthreads[i].started) return 0;
  gthreads[i].started = 1;
  int rc = pthread_create(&gthreads[i].pt, NULL, guest_thread_main, &gthreads[i]);
  fprintf(stderr, "[gt] pthread_create h=%#x rc=%d entry=%#llx\n", h, rc,
          (unsigned long long)gthreads[i].entry);
  return rc;
}
static void thread_wait(uint32_t h) {
  int i = (int)(h - 0x1000);
  if (i >= 0 && i < MAX_GT && gthreads[i].used && gthreads[i].started)
    pthread_join(gthreads[i].pt, NULL);
}
static void thread_close(uint32_t h) {
  int i = (int)(h - 0x1000);
  if (i >= 0 && i < MAX_GT && gthreads[i].used) {
    thread_wait(h);
    gthreads[i].used = 0;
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
  fprintf(stderr, "[gt] main pc=%#llx sp=%#llx x0=%#llx\n",
          (unsigned long long)g.pc, (unsigned long long)g.sp,
          (unsigned long long)g.x[0]);
  for (int i = 0; i < MAX_GT; i++)
    if (gthreads[i].used)
      fprintf(stderr, "[gt] thread %d started=%d finished=%d pc=%#llx sp=%#llx x0=%#llx entry=%#llx\n",
              i, gthreads[i].started, gthreads[i].finished,
              (unsigned long long)gthreads[i].ctx.pc, (unsigned long long)gthreads[i].ctx.sp,
              (unsigned long long)gthreads[i].ctx.x[0], (unsigned long long)gthreads[i].entry);
}

/* ---------- process-wide keys (futex-style guest synchronization) ----------
   Horizon implements critical sections/condvars with svcArbitrateLock and
   svcWaitProcessWideKeyAtomic. Map every key address onto a host mutex+cond so
   waiting guest threads block instead of spinning. */
#define NX_FUTEX_SLOTS 512
typedef struct { pthread_mutex_t m; pthread_cond_t c; } NxFutex;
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

static void svc_wait_key(Ctx *c, uint64_t mutex_addr, uint64_t cond_addr,
                         uint32_t tag, uint64_t timeout) {
  if (mutex_addr) {
    uint32_t *m = guest_u32(c, mutex_addr);
    /* The owner tag may carry the contended bit (0x40000000); Horizon releases
       the mutex if the owner is this waiter. */
    if ((__atomic_load_n(m, __ATOMIC_ACQUIRE) & ~0x40000000u) == tag)
      __atomic_store_n(m, 0, __ATOMIC_RELEASE);
  }
  NxFutex *f = futex_for(cond_addr);
  pthread_mutex_lock(&f->m);
  {
    /* Condition variables permit spurious wakeups. Infinite waits are capped so
       an as-yet-unmodelled guest signal cannot freeze every thread; callers
       re-check their predicate and wait again. */
    uint64_t ns = timeout == ~0ull ? 1000000 : timeout;
    if (ns > 200000000ull) ns = 200000000ull;
    if (ns) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += (time_t)(ns / 1000000000ull);
    ts.tv_nsec += (long)(ns % 1000000000ull);
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
      pthread_cond_timedwait(&f->c, &f->m, &ts);
    }
  }
  pthread_mutex_unlock(&f->m);
  /* Horizon re-acquires the mutex on behalf of the waiter before returning. */
  if (mutex_addr) lock_reacquire(c, mutex_addr, tag);
}

static void svc_signal_key(Ctx *c, uint64_t cond_addr, int32_t count) {
  NxFutex *f = futex_for(cond_addr);
  pthread_mutex_lock(&f->m);
  if (count <= 0) pthread_cond_broadcast(&f->c);
  else while (count-- > 0) pthread_cond_signal(&f->c);
  pthread_mutex_unlock(&f->m);
  (void)c;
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

void nx_svc(Ctx *c, uint32_t imm) {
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
          memcpy(nx_mem + d, nx_mem + s, (size_t)size);
        }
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
      } else if (addr < GUEST_MODULES_END) {
        base = GUEST_MODULES_BASE; size = GUEST_MODULES_END - GUEST_MODULES_BASE; state = 2; perm = 3;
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
      int h = thread_create(x1, x2, x3);
      c->x[0] = h ? 0 : 0xd01; c->x[1] = (uint64_t)h; break;
    }
    case 0x09: c->x[0] = thread_start((uint32_t)x0) == 0 ? 0 : 0xd01; break;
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
    case 0x0e: c->x[0] = 0; c->x[1] = 0; c->x[2] = 15; break;
    case 0x10: c->x[0] = 0; break;
    case 0x11: case 0x12: c->x[0] = 0; break;
    case 0x13: case 0x14: c->x[0] = 0; break;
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
      /* Handles we do not model as events (sessions, threads) are reported as
         signalled, preserving the previous non-blocking behaviour. */
      int ev = -1;
      for (uint32_t i = 0; i < n; i++) if (nx_event_known(hs[i])) { ev = (int)i; break; }
      if (ev >= 0) {
        rc = nx_event_wait(hs[ev], timeout);
        idx = (uint32_t)ev;
      }
      if (out && out + 4 <= nx_mem_size) nx_st32(c, out, idx);
      c->x[0] = rc; c->x[1] = idx;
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
      if (imm == 0x1a) svc_arbitrate_lock(c, x1, (uint32_t)x2);
      else if (imm == 0x1b) svc_arbitrate_unlock(c, x0);
      else if (imm == 0x1c) svc_wait_key(c, x0, x1, (uint32_t)x2, x3);
      else svc_signal_key(c, x0, (int32_t)x1);
      c->x[0] = 0; break;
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
      if (!(x0 & 0x80000000ull)) abort();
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
        case 0: value = 7; break;
        case 1: value = 0x0ffffffff0000000ull; break;
        case 2: value = NX_ALIAS_BASE; break;                 /* AliasRegionAddress */
        case 3: value = NX_ALIAS_SIZE; break;                 /* AliasRegionSize */
        case 4: value = GUEST_HEAP_BASE; break;
        case 5: value = GUEST_HEAP_END - GUEST_HEAP_BASE; break;
        case 6: value = GUEST_HEAP_END; break;                /* TotalMemorySize (pool) */
        case 7: value = g_heap_size; break;                   /* UsedMemorySize */
        case 8: case 10: value = 0; break;
        case 11: value = 0x123456789abcdef0ull; break;
        case 12: value = GUEST_MODULES_BASE; break;           /* AslrRegionAddress */
        case 13: value = NX_ALIAS_BASE - GUEST_MODULES_BASE; break;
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
    case 0x34: case 0x35: c->x[0] = 0; break;
    default:
      c->x[0] = 0; break;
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

static void *watchdog_main(void *arg) {
  (void)arg;
  for (;;) {
    usleep(3000000);
    fprintf(stderr, "[wd] steps=%llu\n", (unsigned long long)nx_steps);
    nx_dump_threads();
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
  // Kernel-provided TLS: ThreadLocalRegion at GUEST_TLS (below the alias region).
  memset(nx_mem + GUEST_TLS, 0, 0x1000);
  g.tpidr_el0 = GUEST_TLS;
  g.tpidrro_el0 = GUEST_TLS;
  g.sp = 0x09F00000ull;  // top of the 64 MiB guest stack region (0x06000000..0x0A000000)
  g.x[0] = 1;            // main module handle
  g.x[1] = 0;
  g.x[2] = 0x08000000ull;  // loader_ready callback
  g.x[3] = 0x08000010ull;  // module initializers
  g.x[4] = 0x08000020ull;  // module finalizers
  fprintf(stderr, "[boot] entering %s at %#llx sp=%#llx\n",
          nx_loader.entry_symbol, (unsigned long long)nx_loader.entry_address,
          (unsigned long long)g.sp);
  g.nx_next = nx_loader.entry_address; nx_dispatch(&g);
  fprintf(stderr, "[boot] entry returned (unexpected)\n");
  append("|entry-returned");
  return 0;
}

EMSCRIPTEN_KEEPALIVE
int nx_boot_default(void) { return nx_boot("/data"); }

static volatile int g_boot_done;
static void *boot_thread(void *p) {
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
#endif
