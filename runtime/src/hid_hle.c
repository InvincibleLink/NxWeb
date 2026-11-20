// Host-side nn::hid replacement (reference input.c, MIT): one full-key controller,
// no shared-memory accessor, no vibration/motion hardware. The game only needs
// valid Npad states to boot; real Gamepad/keyboard input lands in R8.
#include "cpu.h"

#define NPAD_STATE_BYTES 40

static int64_t g_sampling;

static int npad_states(Ctx *c) {
  uint64_t out = c->x[0];
  int32_t max = (int32_t)c->x[1];
  if (max <= 0) { c->x[0] = 0; return 0; }
  uint64_t p = nx_g2p(out, NPAD_STATE_BYTES, c->pc);
  memset(nx_mem + p, 0, NPAD_STATE_BYTES);
  int64_t n = ++g_sampling;
  memcpy(nx_mem + p, &n, 8);
  c->x[0] = 1;
  return 1;
}

void nx_hid_ok(Ctx *c) { c->x[0] = 0; }
void nx_hid_initialize_npad(Ctx *c) { c->x[0] = 0; }
void nx_hid_style(Ctx *c) { c->x[0] = 1; }   /* NpadStyleTag_FullKey */
void nx_hid_npad_states(Ctx *c) { npad_states(c); }
void nx_hid_zero_out(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  c->x[0] = 0;
}
