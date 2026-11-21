// NxWeb guest CPU state and memory interface.
// Guest VAs are identity-mapped into wasm linear memory for the compact layout;
// the alias region goes through a 4 KiB page table (see mem.c).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define NX_MEM_BYTES 0x100000000ull  // 4 GiB wasm32 address space
#define NX_ALIAS_BASE 0xF0000000ull
#define NX_ALIAS_SIZE 0x10000000ull  // 256 MiB
#define NX_ALIAS_PAGES (NX_ALIAS_SIZE >> 12)
#define NX_PAGE_UNMAPPED 0xFFFFFFFFu

typedef union {
  uint8_t b[16];
  uint16_t h[8];
  uint32_t s[4];
  uint64_t d[2];
  float fs[4];
  double fd[2];
} V128;

typedef struct Ctx {
  uint64_t x[31];  // x0..x30; x31 is sp (or zr depending on context)
  uint64_t sp;
  uint64_t pc;
  uint64_t nzcv;  // bit3 N, bit2 Z, bit1 C, bit0 V
  uint64_t fpcr;
  uint32_t fpsr;
  uint64_t tpidr_el0;
  uint64_t tpidrro_el0;
  V128 v[32];
  void *thread;
  int nx_i;          /* emitter temporaries: constant locals per lifted function */
  int64_t nx_k;
  uint8_t nx_b0, nx_b1, nx_b2;
  uint64_t nx_next;  /* target for the tail-call dispatcher */
  uint64_t excl_addr, excl_val;
  int excl_size;
  V128 nx_t;
  double nx_fa, nx_fb;
} Ctx;

extern uint8_t *nx_mem;
extern uint64_t nx_mem_size;
extern uint32_t *nx_alias_map;  // page -> physical offset, or NX_PAGE_UNMAPPED

void nx_fault(uint64_t addr, size_t size, uint64_t pc, const char *what) __attribute__((noreturn));
void nx_unsupported(Ctx *c, uint64_t pc, uint32_t word, const char *what) __attribute__((noreturn));
void nx_dispatch(Ctx *c);
void nx_svc(Ctx *c, uint32_t imm);
void nx_break(Ctx *c, uint32_t imm);
uint64_t nx_read_counter(void);
void nx_tick(Ctx *c, uint64_t pc);
extern uint64_t nx_steps, nx_step_limit;

// Allocate/zero the physical arena (native test harness; wasm uses its memory).
int nx_mem_init(size_t bytes);
void nx_mem_free(void);

static inline uint8_t nx_phys8(uint64_t a) {
  if (a >= nx_mem_size) nx_fault(a, 1, 0, "load8");
  return nx_mem[a];
}
static inline uint16_t nx_phys16(uint64_t a) {
  if (a > nx_mem_size - 2) nx_fault(a, 2, 0, "load16");
  uint16_t v; memcpy(&v, nx_mem + a, 2); return v;
}
static inline uint32_t nx_phys32(uint64_t a) {
  if (a > nx_mem_size - 4) nx_fault(a, 4, 0, "load32");
  uint32_t v; memcpy(&v, nx_mem + a, 4); return v;
}
static inline uint64_t nx_phys64(uint64_t a) {
  if (a > nx_mem_size - 8) nx_fault(a, 8, 0, "load64");
  uint64_t v; memcpy(&v, nx_mem + a, 8); return v;
}
static inline void nx_pst8(uint64_t a, uint8_t v) {
  if (a >= nx_mem_size) nx_fault(a, 1, 0, "store8");
  nx_mem[a] = v;
}
static inline void nx_pst16(uint64_t a, uint16_t v) {
  if (a > nx_mem_size - 2) nx_fault(a, 2, 0, "store16");
  memcpy(nx_mem + a, &v, 2);
}
static inline void nx_pst32(uint64_t a, uint32_t v) {
  if (a > nx_mem_size - 4) nx_fault(a, 4, 0, "store32");
  memcpy(nx_mem + a, &v, 4);
}
static inline void nx_pst64(uint64_t a, uint64_t v) {
  if (a > nx_mem_size - 8) nx_fault(a, 8, 0, "store64");
  memcpy(nx_mem + a, &v, 8);
}

// Resolve a guest address; alias-region pages are redirected to their physical page.
static inline uint64_t nx_g2p(uint64_t addr, size_t size, uint64_t pc) {
  // Pointer authentication (PAC) tags and the SDK's TLS heap tag live in the
  // high bits. The compact guest layout is entirely below 4 GiB, so any tagged
  // pointer whose low 32 bits fall inside the arena is folded back.
  if (addr > 0xFFFFFFFFull && (uint32_t)addr < nx_mem_size)
    addr = (uint32_t)addr;
  if (addr >= NX_ALIAS_BASE && addr < NX_ALIAS_BASE + NX_ALIAS_SIZE) {
    uint32_t phys = nx_alias_map[(addr - NX_ALIAS_BASE) >> 12];
    if (phys == NX_PAGE_UNMAPPED) nx_fault(addr, size, pc, "alias unmapped");
    uint64_t p = (uint64_t)phys + (addr & 0xFFF);
    if (p > nx_mem_size || size > nx_mem_size - p) nx_fault(addr, size, pc, "alias out of range");
    return p;
  }
  if (addr > nx_mem_size || size > nx_mem_size - addr) nx_fault(addr, size, pc, "guest out of range");
  return addr;
}

// Bring-up: the guest's null page (VA 0..0xFFF) is not backed on the console.
// Loads from it read as zero and stores are dropped, so a field read through a
// null object stays null instead of picking up unrelated bytes that could be
// mistaken for a vtable or a function pointer later.
#define NX_NULL_PAGE 0x1000ull
static inline int nx_on_null_page(uint64_t a, size_t sz) { return a < NX_NULL_PAGE; }
static inline void nx_null_page_touch(Ctx *c, uint64_t a, int wr) {
  static unsigned nl, ns;
  unsigned *n = wr ? &ns : &nl;
  if (*n < 12) {
    (*n)++;
    fprintf(stderr, "[np] %s a=%#llx pc=%#llx\n", wr ? "store" : "load",
            (unsigned long long)a, (unsigned long long)c->pc);
  }
}
static inline uint8_t nx_ld8(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 1)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys8(nx_g2p(a, 1, c->pc)); }
static inline uint16_t nx_ld16(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 2)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys16(nx_g2p(a, 2, c->pc)); }
static inline uint32_t nx_ld32(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 4)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys32(nx_g2p(a, 4, c->pc)); }
static inline uint64_t nx_ld64(Ctx *c, uint64_t a) { if (nx_on_null_page(a, 8)) { nx_null_page_touch(c, a, 0); return 0; } return nx_phys64(nx_g2p(a, 8, c->pc)); }
static inline V128 nx_ld128(Ctx *c, uint64_t a) {
  V128 v;
  if (nx_on_null_page(a, 16)) { nx_null_page_touch(c, a, 0); memset(&v, 0, sizeof v); return v; }
  uint64_t p = nx_g2p(a, 16, c->pc);
  memcpy(&v, nx_mem + p, 16);
  return v;
}
static inline void nx_st8(Ctx *c, uint64_t a, uint8_t v);
static inline void nx_st16(Ctx *c, uint64_t a, uint16_t v);
static inline void nx_st32(Ctx *c, uint64_t a, uint32_t v);
static inline void nx_st64(Ctx *c, uint64_t a, uint64_t v);
/* TEMP DEBUG: watch the one-time flag byte [[0x3ce0e78]+0x419]. */
static inline void nx_watch_store(Ctx *c, uint64_t a, unsigned sz, uint64_t v) {
  static int n;
  static int ln;
  if (a < 0x1000ull) {
    if (ln < 120) {
      ln++;
      fprintf(stderr, "[lw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
  if (n >= 40) return;
  if (a >= 0x3ce0e78ull && a < 0x3ce0e80ull) {
    n++;
    fprintf(stderr, "[pl] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x10001100ull && a < 0x10001200ull) {
    n++;
    fprintf(stderr, "[fl] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x32509690ull && a < 0x325096b0ull) {
    n++;
    fprintf(stderr, "[sm] pc=%#llx a=%#llx sz=%u v=%#llx\n",
            (unsigned long long)c->pc, (unsigned long long)a, sz,
            (unsigned long long)v);
  } else if (a >= 0x97821960ull && a < 0x97821980ull) {
    static int hn;
    if (hn < 64) {
      hn++;
      fprintf(stderr, "[hw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  } else if (a >= 0x3250a438ull && a < 0x3250a480ull) {
    static int in;
    if (in < 64) {
      in++;
      fprintf(stderr, "[iw] pc=%#llx a=%#llx sz=%u v=%#llx\n",
              (unsigned long long)c->pc, (unsigned long long)a, sz,
              (unsigned long long)v);
    }
  }
}
static inline void nx_st8(Ctx *c, uint64_t a, uint8_t v) { nx_watch_store(c, a, 1, v); if (nx_on_null_page(a, 1)) { nx_null_page_touch(c, a, 1); return; } nx_pst8(nx_g2p(a, 1, c->pc), v); }
static inline void nx_st16(Ctx *c, uint64_t a, uint16_t v) { nx_watch_store(c, a, 2, v); if (nx_on_null_page(a, 2)) { nx_null_page_touch(c, a, 1); return; } nx_pst16(nx_g2p(a, 2, c->pc), v); }
static inline void nx_st32(Ctx *c, uint64_t a, uint32_t v) { nx_watch_store(c, a, 4, v); if (nx_on_null_page(a, 4)) { nx_null_page_touch(c, a, 1); return; } nx_pst32(nx_g2p(a, 4, c->pc), v); }
static inline void nx_st64(Ctx *c, uint64_t a, uint64_t v) { nx_watch_store(c, a, 8, v); if (nx_on_null_page(a, 8)) { nx_null_page_touch(c, a, 1); return; } nx_pst64(nx_g2p(a, 8, c->pc), v); }
static inline void nx_st128(Ctx *c, uint64_t a, V128 v) {
  if (nx_on_null_page(a, 16)) { nx_null_page_touch(c, a, 1); return; }
  uint64_t p = nx_g2p(a, 16, c->pc);
  memcpy(nx_mem + p, &v, 16);
}
static inline uint8_t *nx_g2h(Ctx *c, uint64_t a, size_t n) { return nx_mem + nx_g2p(a, n, c->pc); }

static inline void nx_alias_bind(uint64_t va, uint64_t phys_off, size_t bytes) {
  uint64_t page = (va - NX_ALIAS_BASE) >> 12;
  size_t pages = (bytes + 0xFFF) >> 12;
  for (size_t i = 0; i < pages; i++) nx_alias_map[page + i] = (uint32_t)(phys_off + (i << 12));
}
static inline void nx_alias_unbind(uint64_t va, size_t bytes) {
  uint64_t page = (va - NX_ALIAS_BASE) >> 12;
  size_t pages = (bytes + 0xFFF) >> 12;
  for (size_t i = 0; i < pages; i++) nx_alias_map[page + i] = NX_PAGE_UNMAPPED;
}
