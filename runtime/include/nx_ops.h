// Condition flags and arithmetic helpers (AArch64 NZCV semantics).
#pragma once

#include "cpu.h"
#include "nx_fp.h"

/* Count of exclusive stores directed at the null page (VA < NX_NULL_PAGE).
   See nx_excl_store: the null page follows the documented read-0 /
   write-discard policy, so exclusive stores there must be no-ops too. */
extern unsigned long nx_excl_null_n;

#define NX_N (1u << 3)
#define NX_Z (1u << 2)
#define NX_C (1u << 1)
#define NX_V (1u << 0)

static inline void nx_set_flags(Ctx *c, int n, int z, int cy, int v) {
  c->nzcv = (n ? NX_N : 0) | (z ? NX_Z : 0) | (cy ? NX_C : 0) | (v ? NX_V : 0);
}
static inline int nx_fN(Ctx *c) { return (c->nzcv & NX_N) != 0; }
static inline int nx_fZ(Ctx *c) { return (c->nzcv & NX_Z) != 0; }
static inline int nx_fC(Ctx *c) { return (c->nzcv & NX_C) != 0; }
static inline int nx_fV(Ctx *c) { return (c->nzcv & NX_V) != 0; }

static inline uint32_t nx_lo32(uint64_t v) { return (uint32_t)v; }
static inline uint32_t nx_hi32(uint64_t v) { return (uint32_t)(v >> 32); }

static inline uint64_t nx_add64(Ctx *c, uint64_t a, uint64_t b, int setflags) {
  uint64_t r = a + b;
  if (setflags) {
    uint64_t carry = (a & b) | ((a | b) & ~r);
    uint64_t ovf = (a ^ r) & (b ^ r);
    nx_set_flags(c, r >> 63, r == 0, carry >> 63, ovf >> 63);
  }
  return r;
}
static inline uint32_t nx_add32(Ctx *c, uint32_t a, uint32_t b, int setflags) {
  uint32_t r = a + b;
  if (setflags) {
    uint32_t carry = (a & b) | ((a | b) & ~r);
    uint32_t ovf = (a ^ r) & (b ^ r);
    nx_set_flags(c, r >> 31, r == 0, carry >> 31, ovf >> 31);
  }
  return r;
}
static inline uint64_t nx_sub64(Ctx *c, uint64_t a, uint64_t b, int setflags) {
  uint64_t r = a - b;
  if (setflags) {
    uint64_t ovf = (a ^ b) & (a ^ r);
    nx_set_flags(c, r >> 63, r == 0, a >= b, ovf >> 63);
  }
  return r;
}
static inline uint32_t nx_sub32(Ctx *c, uint32_t a, uint32_t b, int setflags) {
  uint32_t r = a - b;
  if (setflags) {
    uint32_t ovf = (a ^ b) & (a ^ r);
    nx_set_flags(c, r >> 31, r == 0, a >= b, ovf >> 31);
  }
  return r;
}
static inline uint64_t nx_adc64(Ctx *c, uint64_t a, uint64_t b, int setflags) {
  uint64_t carry = nx_fC(c);
  uint64_t r = a + b + carry;
  if (setflags) {
    uint64_t cy = (a & b) | ((a | b) & ~r);
    uint64_t ovf = (a ^ r) & (b ^ r);
    nx_set_flags(c, r >> 63, r == 0, cy >> 63, ovf >> 63);
  }
  return r;
}
static inline uint32_t nx_adc32(Ctx *c, uint32_t a, uint32_t b, int setflags) {
  uint32_t carry = nx_fC(c);
  uint32_t r = a + b + carry;
  if (setflags) {
    uint32_t cy = (a & b) | ((a | b) & ~r);
    uint32_t ovf = (a ^ r) & (b ^ r);
    nx_set_flags(c, r >> 31, r == 0, cy >> 31, ovf >> 31);
  }
  return r;
}
static inline uint64_t nx_sbc64(Ctx *c, uint64_t a, uint64_t b, int setflags) {
  uint64_t borrow = nx_fC(c) ? 0 : 1;
  uint64_t r = a - b - borrow;
  if (setflags) {
    uint64_t ovf = (a ^ b) & (a ^ r);
    nx_set_flags(c, r >> 63, r == 0, a >= b + borrow, ovf >> 63);
  }
  return r;
}
static inline uint32_t nx_sbc32(Ctx *c, uint32_t a, uint32_t b, int setflags) {
  uint32_t borrow = nx_fC(c) ? 0 : 1;
  uint32_t r = a - b - borrow;
  if (setflags) {
    uint32_t ovf = (a ^ b) & (a ^ r);
    nx_set_flags(c, r >> 31, r == 0, (uint64_t)a >= (uint64_t)b + borrow, ovf >> 31);
  }
  return r;
}

static inline uint64_t nx_logic64(Ctx *c, uint64_t r, int setflags) {
  if (setflags) nx_set_flags(c, r >> 63, r == 0, 0, 0);
  return r;
}
static inline uint32_t nx_logic32(Ctx *c, uint32_t r, int setflags) {
  if (setflags) nx_set_flags(c, r >> 31, r == 0, 0, 0);
  return r;
}

// AArch64 condition code (EQ=0, NE=1, CS=2, CC=3, MI=4, PL=5, VS=6, VC=7,
// HI=8, LS=9, GE=10, LT=11, GT=12, LE=13, AL=14, NV=15).
static inline int nx_cond(Ctx *c, unsigned cond) {
  int n = nx_fN(c), z = nx_fZ(c), cy = nx_fC(c), v = nx_fV(c);
  switch (cond & 0xF) {
    case 0: return z;
    case 1: return !z;
    case 2: return cy;
    case 3: return !cy;
    case 4: return n;
    case 5: return !n;
    case 6: return v;
    case 7: return !v;
    case 8: return cy && !z;
    case 9: return !cy || z;
    case 10: return n == v;
    case 11: return n != v;
    case 12: return !z && n == v;
    case 13: return z || n != v;
    default: return 1;
  }
}

static inline uint64_t nx_zext(uint64_t v, int bits) {
  return bits == 64 ? v : (v & ((1ull << bits) - 1));
}
static inline uint64_t nx_sext(uint64_t v, int bits) {
  if (bits == 64) return v;
  uint64_t m = 1ull << (bits - 1);
  v &= (1ull << bits) - 1;
  return (v ^ m) - m;
}
static inline uint64_t nx_asr(uint64_t v, unsigned s, int bits) {
  if (bits == 64) return (uint64_t)((int64_t)v >> s);
  return (uint32_t)((int32_t)v >> s);
}
static inline uint64_t nx_lsr(uint64_t v, unsigned s, int bits) {
  return nx_zext(v, bits) >> s;
}
static inline uint64_t nx_lsl(uint64_t v, unsigned s, int bits) {
  return nx_zext(nx_zext(v, bits) << s, bits);
}
static inline uint64_t nx_ror(uint64_t v, unsigned s, int bits) {
  v = nx_zext(v, bits);
  s &= bits - 1;
  return s ? ((v >> s) | (v << (bits - s))) & (bits == 64 ? ~0ull : ((1ull << bits) - 1)) : v;
}

static inline uint64_t nx_sdiv64(uint64_t a, uint64_t b) {
  int64_t x = (int64_t)a, y = (int64_t)b;
  if (!y) return 0;
  if (x == INT64_MIN && y == -1) return (uint64_t)INT64_MIN;
  return (uint64_t)(x / y);
}
static inline uint32_t nx_sdiv32(uint32_t a, uint32_t b) {
  int32_t x = (int32_t)a, y = (int32_t)b;
  if (!y) return 0;
  if (x == INT32_MIN && y == -1) return (uint32_t)INT32_MIN;
  return (uint32_t)(x / y);
}
static inline uint64_t nx_udiv64(uint64_t a, uint64_t b) { return b ? a / b : 0; }
static inline uint32_t nx_udiv32(uint32_t a, uint32_t b) { return b ? a / b : 0; }

static inline uint64_t nx_umulh64(uint64_t a, uint64_t b) {
  return (uint64_t)(((__uint128_t)a * (__uint128_t)b) >> 64);
}
static inline uint64_t nx_smulh64(uint64_t a, uint64_t b) {
  return (uint64_t)(((__int128)(int64_t)a * (__int128)(int64_t)b) >> 64);
}

static inline uint64_t nx_excl_load(Ctx *c, uint64_t a, int size) {
  uint64_t v;
  switch (size) {
    case 1: v = nx_ld8(c, a); break;
    case 2: v = nx_ld16(c, a); break;
    case 4: v = nx_ld32(c, a); break;
    default: v = nx_ld64(c, a); break;
  }
  c->excl_addr = a; c->excl_size = size; c->excl_val = v;
  return v;
}

static inline uint32_t nx_excl_store(Ctx *c, uint64_t a, uint64_t v, int size) {
  /* The guest CPU's exclusive monitor is address-granular: the SDK/compilers
     routinely emit an 8-byte LDXR paired with a 4-byte STXR for a 32-bit
     fetch_add (`ldxr x9,[x8]; add w10,w9,#1; stxr w11,w10,[x8]; cbnz w11,-8`).
     Requiring the store width to equal the load width makes every such loop
     spin forever, so match on the address alone and compare only the bytes the
     store actually covers. */
  if (c->excl_addr != a) return 1;
  /* Keep the exclusive path consistent with the documented null-page policy
     (VA < NX_NULL_PAGE: reads return 0, writes are discarded).  Without this,
     a guard word at an absent/null object (x+0x160 with x == 0 -> 0x160) is
     written by the fetch_or below but read back as 0 by nx_excl_load, so the
     release CAS can never match and the frame thread spins forever (stage-12
     livelock).  Log the first occurrences so the null object is not silent. */
  if (nx_on_null_page(a, (size_t)size)) {
    if (nx_excl_null_n < 24)
      fprintf(stderr, "[nx0] excl store at null page a=%#llx sz=%d v=%#llx pc=%#llx lr=%#llx "
                      "tid=%u n=%lu\n",
              (unsigned long long)a, size, (unsigned long long)v,
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              nx_host_tid(), nx_excl_null_n);
    nx_excl_null_n++;
    c->excl_addr = ~0ull;
    return 0;
  }
  uint64_t p = nx_g2p(a, (size_t)size, c->pc);
  int ok = 0;
  if (size == 4 && !(p & 3)) {
    uint32_t expected = (uint32_t)c->excl_val, desired = (uint32_t)v;
    ok = __atomic_compare_exchange_n((uint32_t *)(nx_mem + p), &expected, desired, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  } else if (size == 8 && !(p & 7)) {
    uint64_t expected = c->excl_val, desired = v;
    ok = __atomic_compare_exchange_n((uint64_t *)(nx_mem + p), &expected, desired, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  } else if (size == 4) { /* unaligned: wasm atomics trap, compare non-atomically */
    ok = (nx_ld32(c, a) == (uint32_t)c->excl_val);
    if (ok) nx_st32(c, a, (uint32_t)v);
  } else if (size == 8) {
    ok = (nx_ld64(c, a) == c->excl_val);
    if (ok) nx_st64(c, a, v);
  } else if (size == 1) {
    ok = (nx_ld8(c, a) == (uint8_t)c->excl_val);
    if (ok) nx_st8(c, a, (uint8_t)v);
  } else {
    ok = (nx_ld16(c, a) == (uint16_t)c->excl_val);
    if (ok) nx_st16(c, a, (uint16_t)v);
  }
  /* Aligned CAS bypasses the ordinary store helpers. Record only successful
     writes, after completion; failed exclusives must leave no writer record. */
  if (ok && nx_write_trace_enabled && (size == 4 || size == 8) && !(p & (size - 1)))
    nx_write_trace_span(c, a, p, (size_t)size, 1);
  /* TEMP DEBUG: catch a successful exclusive-store write of the exact bad
     element pointer anywhere in guest memory; the previous [d8x] watch was
     limited to the load-task status word and did not cover stack records. */
  if (ok && ((size == 4 && (uint32_t)v == 0xca674101u) ||
             (size == 8 && v == 0xca674101ull))) {
    static unsigned xb;
    if (xb++ < 40)
      fprintf(stderr, "[xbad] va=%#llx phys=%#llx sz=%d value=%#llx compare=%#llx ok=%u pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)a, (unsigned long long)p, size,
              (unsigned long long)v, (unsigned long long)c->excl_val, (unsigned)ok,
              (unsigned long long)c->pc, (unsigned long long)c->x[30],
              (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
  }
  /* TEMP DEBUG (A17): aligned exclusive CAS writes bypass nx_watch_store.
     Watch only the runtime-resolved load-task status field; compare physical
     addresses so a guest alias of d8+0x40 is included. This is observational
     only and does not alter the exclusive-store result. */
  if (size == 4 && nx_w_d8 && nx_w_d8 + 0x44ull <= nx_mem_size &&
      p == nx_g2p(nx_w_d8 + 0x40ull, 4, c->pc) &&
      nx_ld32(c, 0x3c9f420ull) >= 7) {
    static unsigned d8x_n;
    if (d8x_n++ < 16) {
      uint32_t post = __atomic_load_n((uint32_t *)(nx_mem + p), __ATOMIC_ACQUIRE);
      fprintf(stderr, "[d8x] task_va=%#llx addr_va=%#llx phys=%#llx sz=%d cmp=%#llx desired=%#llx post=%#x ok=%u pc=%#llx lr=%#llx st=%u tid=%u\n",
              (unsigned long long)nx_w_d8,
              (unsigned long long)a, (unsigned long long)p, size,
              (unsigned long long)c->excl_val, (unsigned long long)v, post,
              (unsigned)ok, (unsigned long long)c->pc,
              (unsigned long long)c->x[30], (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  /* TEMP DEBUG: exclusive CAS writes bypass nx_watch_store; catch a successful
     store of the bit0-tagged upper-heap pointer shape (the crashing element's
     0xca674101 form). */
  if (ok && (size == 4 || size == 8) && (v >> 32) == 0) {
    uint64_t vv = v & 0xffffffffull;
    if ((vv & 7ull) == 1ull && vv >= 0xca000000ull && vv < 0xcaa37830ull) {
      static unsigned xp;
      if (xp++ < 60)
        fprintf(stderr, "[xptr] a=%#llx phys=%#llx sz=%d v=%#llx pc=%#llx lr=%#llx st=%u tid=%u\n",
                (unsigned long long)a, (unsigned long long)p, size,
                (unsigned long long)v, (unsigned long long)c->pc,
                (unsigned long long)c->x[30],
                (unsigned)nx_ld32(c, 0x3c9f420ull), nx_host_tid());
    }
  }
  if (ok) c->excl_addr = ~0ull;
  return ok ? 0 : 1;
}

static inline uint32_t nx_rbit32(uint32_t v) { return __builtin_bitreverse32(v); }
static inline uint64_t nx_rbit64(uint64_t v) { return __builtin_bitreverse64(v); }

static inline uint32_t nx_clz32(uint32_t v) { return v ? (uint32_t)__builtin_clz(v) : 32u; }
static inline uint64_t nx_clz64(uint64_t v) { return v ? (uint64_t)__builtin_clzll(v) : 64u; }
static inline uint32_t nx_cls32(uint32_t v) { int32_t s = (int32_t)v; return (s < 0 ? nx_clz32(~v) : nx_clz32(v)) - 1; }
static inline uint64_t nx_cls64(uint64_t v) { int64_t s = (int64_t)v; return (s < 0 ? nx_clz64(~v) : nx_clz64(v)) - 1; }

// Scalar FP helpers.
static inline float nx_fadd_s(float a, float b) { return a + b; }
static inline double nx_fadd_d(double a, double b) { return a + b; }
static inline void nx_fcmp(Ctx *c, double a, double b) {
  if (a != a || b != b) { nx_set_flags(c, 0, 0, 1, 1); return; }  // unordered
  if (a == b) nx_set_flags(c, 0, 1, 1, 0);
  else if (a < b) nx_set_flags(c, 1, 0, 0, 0);
  else nx_set_flags(c, 0, 0, 1, 0);
}
static inline float nx_fmov_w_to_s(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static inline double nx_fmov_x_to_d(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
static inline uint32_t nx_fmov_s_to_w(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
static inline uint64_t nx_fmov_d_to_x(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
