/* Exercise the actual SDK TLS overrides, including their host-side table.
   Unrelated override entry points are discarded by the native linker. */
#include "../../runtime/src/overrides.c"
#include <assert.h>
#include <pthread.h>

/* Every guest slot must be cleared, including slots unused by the new thread.
   Access through the overrides rather than inspecting private storage. */
static void fill(Ctx *c, uint64_t value) {
  for (unsigned slot = 0; slot < NX_TLS_SLOTS; slot++) {
    c->x[0] = slot; c->x[1] = value;
    nx_tls_set(c);
  }
}
static void check(Ctx *c, uint64_t expected) {
  for (unsigned slot = 0; slot < NX_TLS_SLOTS; slot++) {
    c->x[0] = slot; nx_tls_get(c);
    assert(c->x[0] == expected);
  }
}

/* Each worker owns a distinct TLS base, just as live guest threads do.
   Concurrent resets must preserve the other workers' active values. */
static void *worker(void *argument) {
  Ctx c = {0}; c.tpidrro_el0 = (uint64_t)(uintptr_t)argument;
  for (unsigned round = 0; round < 250; round++) {
    nx_tls_reset(c.tpidrro_el0);
    check(&c, 0);
    fill(&c, c.tpidrro_el0);
    check(&c, c.tpidrro_el0);
  }
  return NULL;
}

int main(void) {
  assert(nx_mem_init(GUEST_STACK_REGION) == 0);
  Ctx reused = {0}, live = {0};
  reused.tpidrro_el0 = nx_guest_tls_reset(nx_mem, nx_mem_size, 1);
  live.tpidrro_el0 = nx_guest_tls_reset(nx_mem, nx_mem_size, 2);
  fill(&live, 0x2222);
  /* Reuse the same guest page repeatedly after the previous owner has ended.
     The guest page reset alone does not clear the host-side SDK slots. */
  for (unsigned round = 0; round < 1000; round++) {
    fill(&reused, 0x1111);
    assert(nx_guest_tls_reset(nx_mem, nx_mem_size, 1) == reused.tpidrro_el0);
    nx_tls_reset(reused.tpidrro_el0);
    check(&reused, 0);
    check(&live, 0x2222);
  }
  /* Slot zero and previously unseen bases also start with empty SDK slots.
     Reset is allowed before any GetTlsValue/SetTlsValue call. */
  nx_tls_reset(GUEST_TLS);
  pthread_t workers[4];
  for (unsigned i = 0; i < 4; i++)
    assert(pthread_create(&workers[i], NULL, worker,
           (void *)(uintptr_t)(GUEST_TLS + (i + 3) * GUEST_TLS_PAGE_SIZE)) == 0);
  for (unsigned i = 0; i < 4; i++) assert(pthread_join(workers[i], NULL) == 0);
  check(&live, 0x2222);
  nx_mem_free();
  puts("{\"slots\":256,\"reuses\":2000,\"workers\":4,\"isolation\":true}");
}
