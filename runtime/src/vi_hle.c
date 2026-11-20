// Host-side nn::vi (display/compositor) replacement, following the reference
// hle_vi.c (MacNativeGames, MIT): the host has no vi service, so Initialize is a
// no-op and display/layer/native-window handles are static opaque objects passed
// back to the caller. The NVN/WebGPU layer keys its window off these.
#include "cpu.h"

/* Opaque objects live in guest memory so the game can pass them around. */
#define VI_OBJ_BASE 0x0E200000ull
#define VI_DISPLAY  (VI_OBJ_BASE + 0x1000)
#define VI_LAYER    (VI_OBJ_BASE + 0x2000)
#define VI_WINDOW   (VI_OBJ_BASE + 0x3000)

static int vi_ready;

static void vi_zero_objects(void) {
  if (vi_ready) return;
  if (VI_OBJ_BASE + 0x4000 < nx_mem_size) memset(nx_mem + VI_OBJ_BASE, 0, 0x4000);
  vi_ready = 1;
}

void nx_vi_initialize(Ctx *c) { vi_zero_objects(); c->x[0] = 0; }
void nx_vi_finalize(Ctx *c) { c->x[0] = 0; }
void nx_vi_open_default_display(Ctx *c) {
  vi_zero_objects();
  if (c->x[0]) nx_st64(c, c->x[0], VI_DISPLAY);
  c->x[0] = 0;
}
void nx_vi_create_layer(Ctx *c) {
  vi_zero_objects();
  if (c->x[0]) nx_st64(c, c->x[0], VI_LAYER);
  c->x[0] = 0;
}
void nx_vi_get_native_window(Ctx *c) {
  vi_zero_objects();
  if (c->x[0]) nx_st64(c, c->x[0], VI_WINDOW);
  c->x[0] = 0;
}
void nx_vi_scaling_mode(Ctx *c) { c->x[0] = 0; }
void nx_vi_ok(Ctx *c) { c->x[0] = 0; }

/* GetDisplayVsyncEvent: zero an nn::os::SystemEventType. The runtime's
   svcWaitSynchronization accepts the zeroed handle and returns immediately, so
   the game's frame loop advances while present is a no-op. */
void nx_vi_vsync_event(Ctx *c) {
  vi_zero_objects();
  if (c->x[0] && c->x[0] + 0x40 <= nx_mem_size) memset(nx_mem + c->x[0], 0, 0x40);
  c->x[0] = 0;
}
