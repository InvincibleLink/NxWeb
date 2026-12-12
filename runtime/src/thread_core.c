#include "thread_core.h"

/* CreateThread starts with a single-core mask, including process-default -2.
   Do not silently convert invalid ids into core zero: SDK callers need errors. */
uint32_t nx_core_init(NxCoreState *state, int32_t requested) {
  int32_t core = requested == -2 ? 0 : requested;
  if (core < 0 || core > 2) return NX_CORE_INVALID_ID;
  *state = (NxCoreState){.ideal = core, .current = core, .mask = 1ull << core};
  return 0;
}

/* Horizon validates the ideal/mask pair before committing any state.
   Work on locals so an invalid update cannot migrate a live thread. */
uint32_t nx_core_set(NxCoreState *state, int32_t requested, uint64_t mask) {
  int32_t ideal = requested;
  if (ideal == -2) {
    /* UseProcessValue replaces both fields, regardless of the supplied mask. */
    ideal = 0; mask = 1;
  } else {
    /* Validate the mask before any id-dependent shift, including sentinels. */
    if (mask & ~NX_CORE_ALLOWED_MASK) return NX_CORE_INVALID_ID;
    if (!mask) return NX_CORE_INVALID_COMBINATION;
    /* NoUpdate preserves the prior ideal, including DontCare (-1). */
    if (ideal == -3) ideal = state->ideal;
    if (ideal < -1 || ideal > 2) return NX_CORE_INVALID_ID;
    if (ideal >= 0 && !(mask & (1ull << ideal))) return NX_CORE_INVALID_COMBINATION;
  }
  /* Current-core identity must stay within the new mask after any update.
     An explicit ideal wins; DontCare preserves locality when still allowed.
     This selection does not claim exclusive ownership of a virtual core. */
  int32_t current = state->current;
  if (ideal >= 0) current = ideal;
  else if (current < 0 || current > 2 || !(mask & (1ull << current))) {
    /* With no preference, retain an allowed current core or choose the first.
       Host pthread scheduling is separate from virtual-core identity. */
    for (int32_t core = 0; core < 3; core++) {
      if (mask & (1ull << core)) { current = core; break; }
    }
  }
  /* Commit the validated pair and selected current core together. */
  *state = (NxCoreState){.ideal = ideal, .current = current, .mask = mask};
  return 0;
}
