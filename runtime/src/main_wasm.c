// wasm boot entry: guest memory, loader, SVC/HLE stubs, entry into nn::init::Start.
#include "cpu.h"
#include "loader.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

static Ctx g;
static char g_status[4096];

void nx_cb_ready(Ctx *c) { (void)c; }
void nx_cb_inits(Ctx *c) { (void)c; }
void nx_cb_finis(Ctx *c) { (void)c; }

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
  static unsigned seen[0x100];
  static uint32_t next_handle = 0x100;
  uint64_t x0 = c->x[0], x1 = c->x[1], x2 = c->x[2], x3 = c->x[3];
  if (imm < 0x100 && seen[imm]++ == 0)
    fprintf(stderr, "[svc] first #%#x pc=%#llx x0=%#llx x1=%#llx x2=%#llx x3=%#llx\n",
            imm, (unsigned long long)c->pc, (unsigned long long)x0,
            (unsigned long long)x1, (unsigned long long)x2, (unsigned long long)x3);
  switch (imm) {
    case 0x01: /* SetHeapSize(out, size) */
      c->x[0] = 0; c->x[1] = 0x20000000ull; break;
    case 0x02: case 0x03: case 0x04: case 0x05:
      c->x[0] = 0; break;
    case 0x06: { /* QueryMemory(out, addr) */
      struct { uint64_t base, size; uint32_t state, attr, perm, ipc, device, pad; } info =
        {0x20000000ull, 0xCD500000ull, 0x10, 0, 3, 0, 0, 0};
      if (x0 && x0 + sizeof info <= nx_mem_size) memcpy(nx_mem + x0, &info, sizeof info);
      c->x[0] = 0; c->x[1] = 0; break;
    }
    case 0x07: fprintf(stderr, "[svc] ExitProcess\n"); abort(); break;
    case 0x08: /* CreateThread(out, entry, arg, stack, prio, mask) */
      c->x[0] = 0; c->x[1] = next_handle++; break;
    case 0x09: c->x[0] = 0; break;      /* StartThread */
    case 0x0a: fprintf(stderr, "[svc] ExitThread\n"); break;
    case 0x0b: c->x[0] = 0; break;      /* SleepThread */
    case 0x0c: c->x[0] = 0; c->x[1] = 44; break;
    case 0x0e: c->x[0] = 0; c->x[1] = 0; c->x[2] = 15; break;
    case 0x10: c->x[0] = 0; break;
    case 0x11: case 0x12: c->x[0] = 0; break;
    case 0x13: case 0x14: c->x[0] = 0; break;
    case 0x18: c->x[0] = 0; break;      /* WaitSynchronization */
    case 0x1a: c->x[0] = 0; break;      /* ArbitrateLock */
    case 0x1b: c->x[0] = 0; break;
    case 0x1e: c->x[0] = nx_read_counter(); break;
    case 0x1f: {                        /* ConnectToNamedPort */
      char name[64]; guest_str(name, sizeof name, x1, 64);
      fprintf(stderr, "[svc] ConnectToNamedPort %s\n", name);
      c->x[0] = 0; c->x[1] = next_handle++; break;
    }
    case 0x21: case 0x22: case 0x23: {  /* SendSyncRequest */
      uint64_t tls = c->tpidrro_el0;
      fprintf(stderr, "[ipc] SendSyncRequest handle=%#x tls=%#llx\n",
              (unsigned)x0, (unsigned long long)tls);
      for (int base = 0; base <= 0x180; base += 0x180) {
        uint64_t a = tls + (uint64_t)base;
        if (!tls || a + 64 > nx_mem_size) continue;
        uint32_t *m = (uint32_t *)(nx_mem + a);
        fprintf(stderr, "[ipc] +%#x:", base);
        for (int i = 0; i < 16; i++) fprintf(stderr, " %08x", m[i]);
        fprintf(stderr, "  | ");
        for (int i = 0; i < 64; i++) {
          char ch = (char)((const uint8_t *)m)[i];
          fputc(ch >= 32 && ch < 127 ? ch : '.', stderr);
        }
        fputc('\n', stderr);
      }
      c->x[0] = 0; break;
    }
    case 0x24: c->x[0] = 0; c->x[1] = 1; break;
    case 0x25: c->x[0] = 0; c->x[1] = 1; break;
    case 0x26: {                        /* Break */
      uint32_t reason = 0;
      if (x1 && x2 >= 4 && x1 + 4 <= nx_mem_size) memcpy(&reason, nx_mem + x1, 4);
      fprintf(stderr, "[svc] Break reason=%#llx result=%#x pc=%#llx — SDK assert (unimplemented service reply)\n",
              (unsigned long long)x0, reason, (unsigned long long)c->pc);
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
  if (nx_mem_init(3250ull << 20) != 0) { append("memory-init-failed"); return -1; }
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
  memset(nx_mem + 0x0E000000ull, 0, 0x1000);
  g.tpidr_el0 = 0x0E000000ull;
  g.tpidrro_el0 = 0x0E000000ull;
  g.sp = 0x1F000000ull;  // top of the 256 MiB guest stack region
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
