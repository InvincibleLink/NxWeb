// wasm boot entry: guest memory, loader, SVC/HLE stubs, entry into nn::init::Start.
#include "cpu.h"
#include "loader.h"
#include "ipc.h"
#include <pthread.h>
#include <unistd.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

static Ctx g;
static char g_status[4096];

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
  t->ctx.sp = t->sp;
  t->ctx.x[0] = t->arg;
  uint64_t tls = __atomic_fetch_add(&g_tls_next, 0x1000, __ATOMIC_RELAXED);
  if (tls + 0x1000 < nx_mem_size) memset(nx_mem + tls, 0, 0x1000);
  t->ctx.tpidr_el0 = tls;
  t->ctx.tpidrro_el0 = tls;
  nx_dispatch(&t->ctx, t->entry);
  t->finished = 1;
  return NULL;
}

static int thread_create(uint64_t entry, uint64_t arg, uint64_t sp) {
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
  return pthread_create(&gthreads[i].pt, NULL, guest_thread_main, &gthreads[i]);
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

void nx_hle_unresolved(Ctx *c, uint64_t addr) {
  static unsigned count;
  if (count++ < 32)
    fprintf(stderr, "[hle] unresolved stub called: %#llx (pc=%#llx)\n",
            (unsigned long long)addr, (unsigned long long)c->pc);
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
      const uint64_t image = 0x06000000ull;      /* modules end */
      const uint64_t pool = 0xCD500000ull;       /* BOTW application pool */
      const uint64_t heap_base = 0x0A000000ull;
      if (size > pool - image || size > nx_mem_size - heap_base || (size & 0x1FFFFF)) {
        c->x[0] = 0xd401; c->x[1] = 0;
      } else {
        c->x[0] = 0; c->x[1] = heap_base;
      }
      break;
    }
    case 0x02: case 0x03: case 0x04: case 0x05:
      c->x[0] = 0; break;
    case 0x06: { /* QueryMemory(out, addr) */
      struct { uint64_t base, size; uint32_t state, attr, perm, ipc, device, pad; } info =
        {0x20000000ull, 0xCD500000ull, 0x10, 0, 3, 0, 0, 0};
      if (x0 && x0 + sizeof info <= nx_mem_size) memcpy(nx_mem + x0, &info, sizeof info);
      c->x[0] = 0; c->x[1] = 0; break;
    }
    case 0x07: fprintf(stderr, "[svc] ExitProcess\n"); abort(); break;
    case 0x08: { /* CreateThread(out, entry, arg, stacktop, prio, mask) */
      int h = thread_create(x1, x2, x3);
      c->x[0] = h ? 0 : 0xd01; c->x[1] = (uint64_t)h; break;
    }
    case 0x09: c->x[0] = thread_start((uint32_t)x0) == 0 ? 0 : 0xd01; break;
    case 0x0a: fprintf(stderr, "[svc] ExitThread\n"); break;
    case 0x0b: c->x[0] = 0; break;      /* SleepThread */
    case 0x0c: c->x[0] = 0; c->x[1] = 44; break;
    case 0x0e: c->x[0] = 0; c->x[1] = 0; c->x[2] = 15; break;
    case 0x10: c->x[0] = 0; break;
    case 0x11: case 0x12: c->x[0] = 0; break;
    case 0x13: case 0x14: c->x[0] = 0; break;
    case 0x15: c->x[0] = 0; break;
    case 0x16: thread_close((uint32_t)x0); c->x[0] = 0; break;
    case 0x18: thread_wait((uint32_t)x0); c->x[0] = 0; break;
    case 0x1a: c->x[0] = 0; break;      /* ArbitrateLock */
    case 0x1b: c->x[0] = 0; break;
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
    case 0x29: {                        /* GetInfo(out, id, handle) */
      uint64_t value = 0;
      switch ((unsigned)x1) {
        case 0: value = 7; break;
        case 1: value = 0x0ffffffff0000000ull; break;
        case 2: value = 0x0F000000ull; break;
        case 3: value = 0x10000000ull; break;
        case 4: value = 0x20000000ull; break;
        case 5: value = 0xCD500000ull; break;
        case 6: case 21: value = 0xCD500000ull; break;
        case 7: case 22: value = 0; break;
        case 8: case 10: value = 0; break;
        case 11: value = 0x123456789abcdef0ull; break;
        case 12: value = 0x00100000ull; break;
        case 13: value = 0x10000000ull; break;
        case 14: value = 0x10000000ull; break;
        case 15: value = 0x10000000ull; break;
        case 16: value = 0x2000000ull; break;
        case 17: value = 0; break;
        case 18: value = 0x01007EF00011E000ull; break;
        case 20: value = 0x0E000000ull; break;
        case 23: value = 1; break;
        case 33: value = 0x1000; break;
        default: value = 0; break;
      }
      c->x[0] = 0; c->x[1] = value; break;
    }
    case 0x2a: case 0x2b: case 0x36: c->x[0] = 0; break;
    case 0x2c: case 0x2d: c->x[0] = 0; c->x[1] = 0; break;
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

EMSCRIPTEN_KEEPALIVE
int nx_boot(const char *data_dir) {
  g_status[0] = 0;
  fprintf(stderr, "[boot] data=%s\n", data_dir);
  if (nx_mem_init(3400ull << 20) != 0) { append("memory-init-failed"); return -1; }
  nx_ipc_init();
  int rc = nx_loader_init(data_dir);
  if (rc != 0) { snprintf(g_status, sizeof g_status, "loader-failed:%d", rc); return rc; }
  nx_loader_report();
  snprintf(g_status, sizeof g_status,
           "loaded entry=%#llx cross=%llu unresolved=%llu",
           (unsigned long long)nx_loader.entry_address,
           (unsigned long long)nx_loader.cross,
           (unsigned long long)nx_loader.unresolved);
  memset(&g, 0, sizeof g);
  // Kernel-provided TLS: ThreadLocalRegion at 0x0E000000 (below the alias region).
  memset(nx_mem + 0x06100000ull, 0, 0x1000);
  g.tpidr_el0 = 0x06100000ull;
  g.tpidrro_el0 = 0x06100000ull;
  g.sp = 0x09F00000ull;  // top of the 64 MiB guest stack region (0x06000000..0x0A000000)
  g.x[0] = 1;            // main module handle
  g.x[1] = 0;
  g.x[2] = 0x08000000ull;  // loader_ready callback
  g.x[3] = 0x08000010ull;  // module initializers
  g.x[4] = 0x08000020ull;  // module finalizers
  fprintf(stderr, "[boot] entering %s at %#llx sp=%#llx\n",
          nx_loader.entry_symbol, (unsigned long long)nx_loader.entry_address,
          (unsigned long long)g.sp);
  nx_dispatch(&g, nx_loader.entry_address);
  fprintf(stderr, "[boot] entry returned (unexpected)\n");
  append("|entry-returned");
  return 0;
}

EMSCRIPTEN_KEEPALIVE
int nx_boot_default(void) { return nx_boot("/data"); }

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
