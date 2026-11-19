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

void nx_fault(uint64_t addr, size_t size, uint64_t pc, const char *what) {
  fprintf(stderr, "[nx] guest memory fault: %s addr=%#llx size=%zu pc=%#llx\n",
          what ? what : "?", (unsigned long long)addr, size, (unsigned long long)pc);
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
uint64_t nx_step_limit = 20000000ull;

void nx_tick(Ctx *c, uint64_t pc) {
  if ((++nx_steps & 0xFFFFF) == 0)
    fprintf(stderr, "[tick] %llu steps pc=%#llx sp=%#llx\n",
            (unsigned long long)nx_steps, (unsigned long long)pc, (unsigned long long)c->sp);
  if (nx_steps > nx_step_limit) {
    fprintf(stderr, "[tick] instruction budget exhausted at pc=%#llx sp=%#llx x0=%#llx x1=%#llx\n",
            (unsigned long long)pc, (unsigned long long)c->sp,
            (unsigned long long)c->x[0], (unsigned long long)c->x[1]);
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
