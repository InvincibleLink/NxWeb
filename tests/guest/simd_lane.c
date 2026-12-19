#include <stdint.h>

/* Exercises element-indexed vector moves; the lifter must preserve lane
   indices and broadcast only the addressed source lane. */
void mov_lane(uint32_t *p) {
  __asm__ volatile(
      "ldr q1, [%0]\n"
      "movi v0.16b, #0\n"
      "mov v0.s[3], v1.s[1]\n"
      "dup v2.4s, v1.s[2]\n"
      "mov v0.s[1], v2.s[3]\n"
      "str q0, [%0]\n"
      :
      : "r"(p)
      : "memory", "v0", "v1", "v2");
}

/* Single-lane ld1/st1 forms keep the lane number and post-index update. */
void ld1_lane(uint32_t *p) {
  __asm__ volatile(
      "mov x1, %0\n"
      "mov x2, %0\n"
      "add x2, x2, #8\n"
      "ldr q1, [%0]\n"
      "movi v0.16b, #0\n"
      "mov v0.s[1], v1.s[2]\n"
      "ld1 {v0.s}[3], [x1], #4\n"
      "st1 {v0.s}[3], [x1]\n"
      "st1 {v0.s}[1], [x2]\n"
      :
      : "r"(p)
      : "memory", "x1", "x2", "v0", "v1");
}

/* ld4/ld2 64-bit element lists de-interleave two lanes per register. */
void ld4_lane(uint32_t *p) {
  __asm__ volatile(
      "ldr q1, [%0]\n"
      "movi v0.16b, #0\n"
      "movi v3.16b, #0\n"
      "ld4 {v4.2s, v5.2s, v6.2s, v7.2s}, [%0]\n"
      "mov v0.s[0], v4.s[0]\n"
      "mov v0.s[1], v5.s[1]\n"
      "mov v3.s[0], v6.s[0]\n"
      "mov v3.s[1], v7.s[1]\n"
      "st1 {v0.2s}, [%0]\n"
      "st1 {v3.2s}, [%0], #8\n"
      :
      : "r"(p)
      : "memory", "v0", "v1", "v3", "v4", "v5", "v6", "v7");
}

/* The index vector selects both tables in reverse order. Writing the
   second table in place must not affect subsequent lookups. */
void tbl_pair(uint32_t *p) {
  __asm__ volatile(
      "ldp q0, q1, [%0]\n"
      "movi v2.16b, #39\n"
      "sub v2.16b, v2.16b, v0.16b\n"
      "tbl v1.16b, {v0.16b, v1.16b}, v2.16b\n"
      "str q1, [%0]\n"
      : : "r"(p) : "memory", "v0", "v1", "v2");
}

/* Counts 1, -1, 32 and -128 exercise direction and both width limits.
   The high bytes of each count must have no effect. */
void shift_lanes(uint32_t *p) {
  __asm__ volatile(
      "ldr q0, [%0]\n"
      "movi v1.16b, #129\n"
      "mov w1, #1\n"
      "mov v0.b[0], w1\n"
      "mov w1, #255\n"
      "mov v0.b[4], w1\n"
      "mov w1, #32\n"
      "mov v0.b[8], w1\n"
      "mov w1, #128\n"
      "mov v0.b[12], w1\n"
      "ushl v2.4s, v1.4s, v0.4s\n"
      "sshl v0.4s, v1.4s, v0.4s\n"
      "mov v2.s[3], v0.s[3]\n"
      "str q2, [%0]\n"
      : : "r"(p) : "memory", "x1", "v0", "v1", "v2");
}

/* An 8B result clears the upper half even if the destination aliases
   the table. Unsigned byte subtraction produces an invalid last index. */
void tbl_short(uint32_t *p) {
  __asm__ volatile(
      "ldr q0, [%0]\n"
      "movi v1.8b, #22\n"
      "sub v1.8b, v1.8b, v0.8b\n"
      "tbl v0.8b, {v0.16b}, v1.8b\n"
      "str q0, [%0]\n"
      : : "r"(p) : "memory", "v0", "v1");
}

/* Widen in place so stores to early lanes would overwrite later inputs
   if the source were read incrementally from the destination. */
void widen_bounds(uint32_t *p) {
  __asm__ volatile(
      "ldr q0, [%0]\n"
      "ushll v0.4s, v0.4h, #0\n"
      "str q0, [%0]\n"
      : : "r"(p) : "memory", "v0");
}

/* A negative halfword must extend its sign before the shift.
   Selecting the upper half also distinguishes the two source ranges. */
void widen_signed(uint32_t *p) {
  __asm__ volatile(
      "ldr q0, [%0]\n"
      "mvn v0.16b, v0.16b\n"
      "sshll2 v0.4s, v0.8h, #1\n"
      "str q0, [%0]\n"
      : : "r"(p) : "memory", "v0");
}

/* All sources alias the destination. The second pair must still come
   from the original lane 1 after the first pair has been written. */
void zip_self(uint32_t *p) {
  __asm__ volatile("ldr q0, [%0]\n"
                   "zip1 v0.4s, v0.4s, v0.4s\n"
                   "str q0, [%0]\n"
                   : : "r"(p) : "memory", "v0");
}

/* REV64 exchanges whole words. A 64-bit result clears the other half. */
void reverse_words(uint32_t *p) {
  __asm__ volatile("ldr q0, [%0]\n"
                   "rev64 v0.2s, v0.2s\n"
                   "str q0, [%0]\n"
                   : : "r"(p) : "memory", "v0");
}

/* Pairwise addition reads both copies before publishing either sum. */
void sum_self(uint32_t *p) {
  __asm__ volatile("ldr q0, [%0]\n"
                   "movi v0.2s, #1\n"
                   "scvtf v0.2s, v0.2s\n"
                   "faddp v0.2s, v0.2s, v0.2s\n"
                   "str q0, [%0]\n"
                   : : "r"(p) : "memory", "v0");
}

/* A short extraction crosses the register boundary after byte seven,
   even though the first source has nonzero bytes in its upper half. */
void extract_short(uint32_t *p) {
  __asm__ volatile("ldp q0, q1, [%0]\n"
                   "ext v1.8b, v0.8b, v1.8b, #6\n"
                   "str q1, [%0]\n"
                   : : "r"(p) : "memory", "v0", "v1");
}

/* MSL fills the low bits with ones while LSL fills them with zeros.
   Storing the two low halves also checks the different element widths. */
void immediate_lanes(uint32_t *p) {
  __asm__ volatile("movi v0.2s, #45, msl #16\n"
                   "movi v1.4h, #129, lsl #8\n"
                   "stp d0, d1, [%0]\n"
                   : : "r"(p) : "memory", "v0", "v1");
}
