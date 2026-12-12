/* Private Horizon core-affinity model for the HLE thread table.
   The application is allowed cores 0..2; process-default core is zero.
   Values follow the BOTW path in MacNativeGames shared/runtime/threads.c. */
#pragma once
#include <stdint.h>

#define NX_CORE_ALLOWED_MASK 7ull
#define NX_CORE_INVALID_ID 0xE201u
#define NX_CORE_INVALID_COMBINATION 0xE801u

typedef struct {
  int32_t ideal, current;
  uint64_t mask;
} NxCoreState;

/* CreateThread accepts explicit cores or -2 (process default).
   Failure must leave the caller's state unchanged. */
uint32_t nx_core_init(NxCoreState *state, int32_t requested);
/* SetThreadCoreMask additionally accepts -1 (no preference) and -3 (keep ideal).
   Current is a stable allowed virtual core; this does not serialize execution. */
uint32_t nx_core_set(NxCoreState *state, int32_t requested, uint64_t mask);
