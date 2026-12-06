#include "guest_layout.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>

int main(void) {
  const uint64_t size = 0x10000000;
  uint8_t *memory = calloc(1, size); assert(memory);
  memset(memory + GUEST_HEAP_BASE, 0xa5, size - GUEST_HEAP_BASE);
  for (unsigned slot = 0; slot < GUEST_TLS_SLOT_COUNT; slot++) {
    uint64_t tls = nx_guest_tls_reset(memory, size, slot); assert(tls);
    assert(tls >= GUEST_MODULES_END && tls + GUEST_TLS_PAGE_SIZE <= GUEST_STACK_REGION);
    memset(memory + tls, (slot % 254) + 1, GUEST_TLS_PAGE_SIZE);
  }
  uint8_t boot = memory[GUEST_TLS];
  for (unsigned n = 0; n < 10000; n++) {
    unsigned slot = 1 + n % GUEST_THREAD_SLOTS;
    uint64_t tls = nx_guest_tls_reset(memory, size, slot);
    assert(tls == GUEST_TLS + slot * GUEST_TLS_PAGE_SIZE);
    for (unsigned b = 0; b < GUEST_TLS_PAGE_SIZE; b++) assert(memory[tls + b] == 0);
  }
  assert(memory[GUEST_TLS] == boot);
  assert(nx_guest_tls_reset(memory, size, GUEST_TLS_SLOT_COUNT) == 0);
  assert(nx_guest_tls_reset(memory, GUEST_TLS + GUEST_TLS_PAGE_SIZE - 1, 0) == 0);
  for (uint64_t i = GUEST_HEAP_BASE; i < size; i++) assert(memory[i] == 0xa5);
  assert(GUEST_TLS + GUEST_TLS_SLOT_COUNT * GUEST_TLS_PAGE_SIZE <= GUEST_EXC_CTX);
  assert(GUEST_EXC_CTX + 0x1000 <= GUEST_STACK_REGION);
  assert(GUEST_STACK_REGION + GUEST_STACK_REGION_SIZE == 0x09f00000ull);
  free(memory); puts("{\"slots\":513,\"reuses\":10000,\"heapPreserved\":true}");
}
