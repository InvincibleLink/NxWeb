// Host-side nn::hid replacement (reference input.c, MIT): one full-key controller,
// no shared-memory accessor, no vibration/motion hardware. The game only needs
// valid Npad states to boot; real Gamepad/keyboard input lands in R8.
#include "cpu.h"

#define NPAD_STATE_BYTES 40

/* Full-key NpadState (SDK 7.x, 40 bytes): sampling, buttons, left/right stick,
   attributes. The reference fills attributes=1 for the connected controller;
   the game treats a zeroed state as no input at all. */
typedef struct {
  int64_t sampling;
  uint64_t buttons;
  int32_t lx, ly, rx, ry;
  uint32_t attributes, pad;
} NpadState;
_Static_assert(sizeof(NpadState) == NPAD_STATE_BYTES, "Npad full-key ABI");

static int64_t g_sampling;
/* Written by the host through nx_set_pad() (JS calls the wasm export on the
   main module); guest threads run in nested wasm workers sharing memory. */
static volatile uint64_t g_pad_buttons;
static volatile int32_t g_pad_lx, g_pad_ly, g_pad_rx, g_pad_ry;

void nx_set_pad(uint64_t buttons, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
  g_pad_buttons = buttons;
  g_pad_lx = lx; g_pad_ly = ly; g_pad_rx = rx; g_pad_ry = ry;
}

static int npad_states(Ctx *c) {
  uint64_t out = c->x[0];
  int32_t max = (int32_t)c->x[1];
  if (max <= 0) { c->x[0] = 0; return 0; }
  uint64_t p = nx_g2p(out, NPAD_STATE_BYTES, c->pc);
  NpadState st;
  memset(&st, 0, sizeof st);
  st.sampling = ++g_sampling;
  st.buttons = g_pad_buttons;
  st.lx = g_pad_lx; st.ly = g_pad_ly; st.rx = g_pad_rx; st.ry = g_pad_ry;
  st.attributes = 1;
  memcpy(nx_mem + p, &st, sizeof st);
  { /* TEMP DEBUG: confirm the game polls input and sees our synthetic pad */
    static unsigned hs;
    static uint64_t last_btn;
    static unsigned edges;
    if (st.sampling == 1)
      fprintf(stderr, "[hid] first poll tid=%u id=%u cnt=%d buttons=%#llx lr=%#llx\n",
              nx_host_tid(), (unsigned)c->x[2], max,
              (unsigned long long)st.buttons, (unsigned long long)c->x[30]);
    if (st.buttons != last_btn && edges++ < 60) {
      last_btn = st.buttons;
      fprintf(stderr, "[hid] edge tid=%u sampling=%lld buttons=%#llx id=%u\n",
              nx_host_tid(), (long long)st.sampling,
              (unsigned long long)st.buttons, (unsigned)c->x[2]);
    }
    if (st.buttons && hs++ < 8)
      fprintf(stderr, "[hid] npad tid=%u sampling=%lld buttons=%#llx attr=%u\n",
              nx_host_tid(), (long long)st.sampling,
              (unsigned long long)st.buttons, (unsigned)st.attributes);
    if (st.sampling % 50000 == 0) {
      uint32_t idref = c->x[2] ? nx_ld32(c, c->x[2]) : 0xffffffffu;
      fprintf(stderr, "[hid] poll tid=%u sampling=%lld id=%#x cnt=%d buttons=%#llx lr=%#llx\n",
              nx_host_tid(), (long long)st.sampling, idref, max,
              (unsigned long long)st.buttons, (unsigned long long)c->x[30]);
    }
  }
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
