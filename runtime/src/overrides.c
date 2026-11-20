// Symbol-level HLE overrides: the reference runtime resolves these imports to host
// functions; the AOT build intercepts the same SDK entry points in the dispatcher.
#include "cpu.h"

typedef void (*OvFn)(Ctx *);
typedef struct { uint64_t a; OvFn f; } Ov;
extern int nx_override(Ctx *c, uint64_t a);

static void ret0(Ctx *c) { c->x[0] = 0; }
static void ret_mode(Ctx *c) { c->x[0] = 1; }              /* Docked */
static void ret_perf(Ctx *c) { c->x[0] = 0; }
static void ret_user(Ctx *c) { c->x[0] = 1; }
static void ret_lang(Ctx *c) { c->x[0] = 0x53552d6e65ull; } /* "en-US" */
static void ret_prog(Ctx *c) { c->x[0] = 0; }
static void vol_balance(Ctx *c) {
  if (c->x[0]) nx_st32(c, c->x[0], 0x3f800000u);
  if (c->x[1]) nx_st32(c, c->x[1], 0x3f800000u);
  c->x[0] = 0;
}
static void finish_logo(Ctx *c) { c->x[0] = 0; }
static void write0_bool(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }
static void pctl_flags(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }

#define SDK(a) (0x04000000ull + (a))
static const Ov ovs[] = {
  { SDK(0x54a10), ret0 },  /* nn::am::InitializeApplicationInterfaces */
  { SDK(0x54d20), ret0 },  /* nn::am::FinalizeApplicationInterfaces */
  { SDK(0x322da0), ret_mode },  /* oe::GetOperationMode */
  { SDK(0x323270), ret_lang },  /* oe::GetDesiredLanguage */
  { SDK(0x322e00), ret_perf },  /* oe::GetPerformanceMode */
  { SDK(0x322e60), ret0 },      /* oe::SetCpuBoostMode */
  { SDK(0x322920), vol_balance }, /* oe::GetExpectedVolumeBalance */
  { SDK(0x3228b0), ret0 },      /* oe::SetExpectedVolumeBalance */
  { SDK(0x321970), finish_logo }, /* oe::FinishStartupLogo */
  { SDK(0x55520), ret_user },   /* am::GetAppletResourceUserId */
  { SDK(0x7e360), ret_prog },   /* applet::GetPreviousProgramIndex */
  { SDK(0x332e30), ret0 },      /* pctl::detail::ipc::InitializeIpcSessionIfNeeded */
  { SDK(0x3334c0), ret0 },      /* pctl::detail::ipc::InitializeWatcherIpcSessionIfNeeded */
  { SDK(0x331640), ret0 },      /* pctl::GetPlayTimerRemainingTime */
  { SDK(0x331450), ret0 },      /* pctl::IsRestrictedSystemSettingsEntered */
  { SDK(0x3304a0), pctl_flags },/* pctl::IsAllFeaturesDisabled(bool*) */
  { SDK(0x34e260), pctl_flags },/* settings::detail::GetPctlReadyFlag(bool*) */
};

int nx_override(Ctx *c, uint64_t a) {
  for (unsigned i = 0; i < sizeof ovs / sizeof ovs[0]; i++)
    if (ovs[i].a == a) { ovs[i].f(c); return 1; }
  return 0;
}
