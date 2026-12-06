#pragma once
#include <stdint.h>
#include <string.h>

#define GUEST_MODULES_BASE 0x01000000ull
#define GUEST_MODULES_END  0x06000000ull
#define GUEST_STACK_REGION 0x06400000ull
#define GUEST_STACK_REGION_SIZE 0x03B00000ull
#define GUEST_MAIN_STACK_TOP 0x0A000000ull
#define GUEST_HEAP_BASE    0x0A000000ull
#define GUEST_HEAP_END     0xCD500000ull
/* Kernel-owned pages occupy a reservation between modules and SDK stacks,
   outside the application heap. The arena size and heap budget do not grow. */
#define GUEST_TLS          0x06000000ull
#define GUEST_EXC_CTX      0x06300000ull
#define GUEST_TLS_PAGE_SIZE 0x1000ull
#define GUEST_THREAD_SLOTS 512u
#define GUEST_TLS_SLOT_COUNT (GUEST_THREAD_SLOTS + 1u)

_Static_assert(GUEST_MODULES_END <= GUEST_TLS, "TLS overlaps modules");
_Static_assert(GUEST_TLS + GUEST_TLS_SLOT_COUNT * GUEST_TLS_PAGE_SIZE <= GUEST_EXC_CTX,
               "TLS slots overlap exception context");
_Static_assert(GUEST_EXC_CTX + GUEST_TLS_PAGE_SIZE <= GUEST_STACK_REGION,
               "exception context overlaps SDK stacks");
_Static_assert(GUEST_STACK_REGION + GUEST_STACK_REGION_SIZE < GUEST_HEAP_BASE,
               "SDK stacks overlap heap");

/* Slot zero belongs to boot. Worker slots are reused only after their host
   thread has joined, so resetting one cannot erase another live thread's TLS. */
static inline uint64_t nx_guest_tls_reset(uint8_t *memory, uint64_t memory_size,
                                          unsigned slot) {
  if (slot >= GUEST_TLS_SLOT_COUNT) return 0;
  uint64_t address = GUEST_TLS + slot * GUEST_TLS_PAGE_SIZE;
  if (address > memory_size || memory_size - address < GUEST_TLS_PAGE_SIZE) return 0;
  memset(memory + address, 0, GUEST_TLS_PAGE_SIZE);
  return address;
}
