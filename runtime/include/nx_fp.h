// AArch64 scalar FP-to-integer result bits (default FPCR environment).
#pragma once
#include <stdint.h>
#include <math.h>

static inline uint64_t nx_fp_to_int(double v, unsigned bits, int is_signed, int mode) {
  if (isnan(v)) return 0;
  switch (mode) {
    case 1: v = floor(v); break;
    case 2: v = ceil(v); break;
    case 3: v = round(v); break;
    case 4: v = rint(v); break;
    default: v = trunc(v); break;
  }
  uint64_t mask = bits == 32 ? UINT32_MAX : UINT64_MAX;
  double limit = ldexp(1.0, is_signed ? bits - 1 : bits);
  if (is_signed) {
    if (v >= limit) return mask >> 1;
    if (v <= -limit) return (UINT64_C(1) << (bits - 1));
    return (uint64_t)(int64_t)v & mask;
  }
  if (v <= 0) return 0;
  if (v >= limit) return mask;
  return (uint64_t)v & mask;
}
