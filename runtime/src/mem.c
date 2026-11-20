#include "cpu.h"
#include <stdarg.h>
#include <time.h>

uint8_t *nx_mem = NULL;
uint64_t nx_mem_size = 0;
uint32_t *nx_alias_map = NULL;

int nx_mem_init(size_t bytes) {
  nx_mem = (uint8_t *)calloc(1, bytes);
  if (!nx_mem) return -1;
  nx_mem_size = bytes;
  nx_alias_map = (uint32_t *)malloc(sizeof(uint32_t) * NX_ALIAS_PAGES);
  if (!nx_alias_map) { free(nx_mem); nx_mem = NULL; return -1; }
  for (size_t i = 0; i < NX_ALIAS_PAGES; i++) nx_alias_map[i] = NX_PAGE_UNMAPPED;
  return 0;
}

void nx_mem_free(void) {
  free(nx_mem); nx_mem = NULL; nx_mem_size = 0;
  free(nx_alias_map); nx_alias_map = NULL;
}

// The wasm boot defines this; native test runners link without it.
__attribute__((weak)) Ctx *nx_cur_ctx;
__attribute__((weak)) void nx_fault(uint64_t addr, size_t size, uint64_t pc, const char *what) {
  fprintf(stderr, "[nx] guest memory fault: %s addr=%#llx size=%zu pc=%#llx\n",
          what ? what : "?", (unsigned long long)addr, size, (unsigned long long)pc);
  if (nx_cur_ctx) {
    Ctx *c = nx_cur_ctx;
    fprintf(stderr, "[nx] regs x0=%#llx x1=%#llx x19=%#llx x20=%#llx x21=%#llx x22=%#llx lr=%#llx\n",
            (unsigned long long)c->x[0], (unsigned long long)c->x[1],
            (unsigned long long)c->x[19], (unsigned long long)c->x[20],
            (unsigned long long)c->x[21], (unsigned long long)c->x[22],
            (unsigned long long)c->x[30]);
    uint64_t obj = c->x[21];
    if (obj && obj + 8 <= nx_mem_size) {
      uint64_t vt = 0; memcpy(&vt, nx_mem + obj, 8);
      uint64_t m60 = 0;
      if (vt && vt + 0x68 <= nx_mem_size) memcpy(&m60, nx_mem + vt + 0x60, 8);
      fprintf(stderr, "[nx] x21 obj=%#llx vtable=%#llx vt+0x60=%#llx\n",
              (unsigned long long)obj, (unsigned long long)vt, (unsigned long long)m60);
    }
    uint64_t fp = c->x[29];
    for (int i = 0; i < 12 && fp && fp + 16 <= nx_mem_size; i++) {
      uint64_t prev, ret;
      memcpy(&prev, nx_mem + fp, 8); memcpy(&ret, nx_mem + fp + 8, 8);
      fprintf(stderr, "[nx]   frame[%d] fp=%#llx ret=%#llx\n", i,
              (unsigned long long)fp, (unsigned long long)ret);
      if (prev <= fp) break;
      fp = prev;
    }
  }
  abort();
}

void nx_unsupported(Ctx *c, uint64_t pc, uint32_t word, const char *what) {
  fprintf(stderr, "[nx] unsupported instruction at %#llx: %s word=%08x x0=%#llx x1=%#llx sp=%#llx\n",
          (unsigned long long)pc, what ? what : "?", word,
          (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->sp);
  abort();
}

__attribute__((weak)) void nx_dispatch(Ctx *c, uint64_t target) {
  fprintf(stderr, "[nx] indirect branch to unlifted guest address %#llx (pc=%#llx)\n",
          (unsigned long long)target, (unsigned long long)c->pc);
  abort();
}

uint64_t nx_read_counter(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  uint64_t ns = (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
  // Horizon's CNTFRQ is 19.2 MHz: 192 ticks per 10 microseconds.
  return ns * 192ull / 10000ull;
}

uint64_t nx_steps = 0;
uint64_t nx_step_limit = 200000000ull;
__attribute__((weak)) void nx_dump_threads(void) {}

void nx_tick(Ctx *c, uint64_t pc) {
  uint64_t s = __atomic_add_fetch(&nx_steps, 1, __ATOMIC_RELAXED);
  if ((s & 0xFFFFF) == 0)
    fprintf(stderr, "[tick] %llu steps pc=%#llx sp=%#llx\n",
            (unsigned long long)s, (unsigned long long)pc, (unsigned long long)c->sp);
  if (s > nx_step_limit) {
    fprintf(stderr, "[tick] instruction budget exhausted at pc=%#llx sp=%#llx x0=%#llx x1=%#llx\n",
            (unsigned long long)pc, (unsigned long long)c->sp,
            (unsigned long long)c->x[0], (unsigned long long)c->x[1]);
    nx_dump_threads();
    abort();
  }
}

__attribute__((weak)) void nx_svc(Ctx *c, uint32_t imm) {
  fprintf(stderr, "[nx] unimplemented SVC %#x at pc=%#llx x0=%#llx x1=%#llx x2=%#llx\n",
          imm, (unsigned long long)c->pc, (unsigned long long)c->x[0],
          (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
  abort();
}

__attribute__((weak)) void nx_break(Ctx *c, uint32_t imm) {
  fprintf(stderr, "[nx] guest BRK #%u at pc=%#llx\n", imm, (unsigned long long)c->pc);
  abort();
}
