/* Exercise the affinity policy used by the SVC implementation.
   Expected masks/errors follow the BOTW Horizon core-id contract. */
#include "../../runtime/src/thread_core.h"
#include <assert.h>
#include <stdio.h>

static void unchanged(NxCoreState before, NxCoreState after) {
  assert(before.ideal == after.ideal && before.current == after.current && before.mask == after.mask);
}

int main(void) {
  NxCoreState state = {.ideal = 2, .current = 2, .mask = 4};
  /* CreateThread accepts only an application core or process-default -2.
     Failed requests cannot consume or alter an existing state reservation. */
  /* Application cores stop at two; -1 and -3 are not creation sentinels.
     Only the process-default sentinel is resolved during creation. */
  const int32_t bad_create[] = {-3, -1, 3, 31};
  for (unsigned i = 0; i < sizeof bad_create / sizeof bad_create[0]; i++) {
    NxCoreState before = state;
    assert(nx_core_init(&state, bad_create[i]) == NX_CORE_INVALID_ID);
    unchanged(before, state);
  }
  /* All three allowed ids start with single-bit masks, not the process mask.
     This prevents fresh threads from inheriting an unrelated ideal core. */
  for (int32_t core = 0; core < 3; core++) {
    assert(nx_core_init(&state, core) == 0);
    assert(state.current == core && state.ideal == core && state.mask == (1ull << core));
  }
  assert(nx_core_init(&state, -2) == 0);
  assert(state.current == 0 && state.mask == 1);

  /* A requested ideal must belong to the supplied allowed mask.
     Invalid updates leave ideal, current, and mask unchanged together. */
  /* Include both out-of-range ids and masks with disallowed bits.
     A zero mask has a distinct InvalidCombination result. */
  const struct { int32_t ideal; uint64_t mask; uint32_t error; } bad_set[] = {
    {1, 1, NX_CORE_INVALID_COMBINATION}, {0, 0, NX_CORE_INVALID_COMBINATION},
    {3, 7, NX_CORE_INVALID_ID}, {-4, 7, NX_CORE_INVALID_ID},
    {-1, 8, NX_CORE_INVALID_ID}, {-1, UINT64_MAX, NX_CORE_INVALID_ID},
  };
  for (unsigned i = 0; i < sizeof bad_set / sizeof bad_set[0]; i++) {
    NxCoreState before = state;
    assert(nx_core_set(&state, bad_set[i].ideal, bad_set[i].mask) == bad_set[i].error);
    unchanged(before, state);
  }
  /* An explicit core change updates the queried current core immediately.
     The HLE holds its affinity lock around this same policy function. */
  assert(nx_core_set(&state, 2, 4) == 0);
  assert(state.ideal == 2 && state.current == 2 && state.mask == 4);
  /* NoUpdate retains ideal even if the allowed mask expands. */
  assert(nx_core_set(&state, -3, 7) == 0);
  assert(state.ideal == 2 && state.current == 2 && state.mask == 7);
  /* Keeping ideal core two with a mask excluding it must be rejected. */
  NxCoreState before = state;
  assert(nx_core_set(&state, -3, 3) == NX_CORE_INVALID_COMBINATION);
  unchanged(before, state);
  /* DontCare retains an allowed current core, or moves inside the new mask.
     UseProcessValue replaces the mask as well as the ideal core. */
  assert(nx_core_set(&state, -1, 7) == 0 && state.current == 2 && state.ideal == -1);
  assert(nx_core_set(&state, -1, 2) == 0 && state.current == 1 && state.mask == 2);
  assert(nx_core_set(&state, -3, 3) == 0 && state.current == 1 && state.ideal == -1);
  assert(nx_core_set(&state, -2, 0) == 0 && state.current == 0 && state.ideal == 0 && state.mask == 1);
  /* Successful special-id updates must retain or replace the mask exactly.
     The summary counts the exercised creation ids and invalid mask pairs. */
  puts("{\"createIds\":8,\"invalidMasks\":6,\"specialIds\":3,\"atomicUpdates\":true}");
}
