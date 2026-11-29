// Bitfield insert/extract boundaries and the random-float mantissa path.
.text

.macro BIT name, op, dst, src, lsb, width
.global \name
.type \name, %function
\name:
  \op \dst, \src, #\lsb, #\width
  ret
.size \name, .-\name
.endm

BIT bfxil_32_0_32, bfxil, w0, w1, 0, 32
BIT bfxil_32_0_31, bfxil, w0, w1, 0, 31
BIT bfxil_32_1_1, bfxil, w0, w1, 1, 1
BIT bfxil_32_1_31, bfxil, w0, w1, 1, 31
BIT bfxil_32_4_8, bfxil, w0, w1, 4, 8
BIT bfxil_32_9_23, bfxil, w0, w1, 9, 23
BIT bfxil_32_16_16, bfxil, w0, w1, 16, 16
BIT bfxil_32_31_1, bfxil, w0, w1, 31, 1
BIT bfxil_32_same, bfxil, w0, w0, 9, 23
BIT bfxil_32_zero, bfxil, w0, wzr, 9, 23
BIT bfi_32_0_32, bfi, w0, w1, 0, 32
BIT bfi_32_0_31, bfi, w0, w1, 0, 31
BIT bfi_32_1_1, bfi, w0, w1, 1, 1
BIT bfi_32_1_31, bfi, w0, w1, 1, 31
BIT bfi_32_4_8, bfi, w0, w1, 4, 8
BIT bfi_32_9_23, bfi, w0, w1, 9, 23
BIT bfi_32_16_16, bfi, w0, w1, 16, 16
BIT bfi_32_31_1, bfi, w0, w1, 31, 1
BIT bfi_32_same, bfi, w0, w0, 9, 23
BIT bfi_32_zero, bfi, w0, wzr, 9, 23
BIT bfxil_64_0_64, bfxil, x0, x1, 0, 64
BIT bfxil_64_0_63, bfxil, x0, x1, 0, 63
BIT bfxil_64_1_1, bfxil, x0, x1, 1, 1
BIT bfxil_64_1_63, bfxil, x0, x1, 1, 63
BIT bfxil_64_4_8, bfxil, x0, x1, 4, 8
BIT bfxil_64_9_55, bfxil, x0, x1, 9, 55
BIT bfxil_64_32_32, bfxil, x0, x1, 32, 32
BIT bfxil_64_63_1, bfxil, x0, x1, 63, 1
BIT bfxil_64_same, bfxil, x0, x0, 9, 55
BIT bfxil_64_zero, bfxil, x0, xzr, 9, 55
BIT bfi_64_0_64, bfi, x0, x1, 0, 64
BIT bfi_64_0_63, bfi, x0, x1, 0, 63
BIT bfi_64_1_1, bfi, x0, x1, 1, 1
BIT bfi_64_1_63, bfi, x0, x1, 1, 63
BIT bfi_64_4_8, bfi, x0, x1, 4, 8
BIT bfi_64_9_55, bfi, x0, x1, 9, 55
BIT bfi_64_32_32, bfi, x0, x1, 32, 32
BIT bfi_64_63_1, bfi, x0, x1, 63, 1
BIT bfi_64_same, bfi, x0, x0, 9, 55
BIT bfi_64_zero, bfi, x0, xzr, 9, 55

.global random_float_bits
.type random_float_bits, %function
random_float_bits:
  mov w1, #0x3f800000
  bfxil w1, w0, #9, #23
  fmov s0, w1
  fmov s1, #1.0
  fsub s0, s0, s1
  fmov w0, s0
  ret
.size random_float_bits, .-random_float_bits
