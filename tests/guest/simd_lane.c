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
