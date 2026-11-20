// Symbol-level HLE overrides: the reference runtime resolves these imports to host
// functions; the AOT build intercepts the same SDK entry points in the dispatcher.
#include "cpu.h"

typedef void (*OvFn)(Ctx *);
typedef struct { uint64_t a; OvFn f; } Ov;
extern int nx_override(Ctx *c, uint64_t a);

static void ret0(Ctx *c) { c->x[0] = 0; }
extern int nx_stack_guard_ok(uint64_t dst, uint64_t size, uint64_t reserve);
static void nx_aoc_list(Ctx *c) { c->x[0] = 0; } /* ListAddOnContent: no DLC content */
static void nx_check_guard(Ctx *c) {
  int ok = nx_stack_guard_ok(c->x[1], c->x[2], c->x[3]);
  static unsigned gl;
  if (!ok && gl++ < 12)
    fprintf(stderr, "[as] CheckGuardSpace FAIL dst=%#llx size=%#llx\n",
            (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
  c->x[0] = ok ? 1 : 0;
}

/* AddressSpaceAllocator::AllocateSpace(this, size, align): a host bump allocator
   over the region described by the allocator's own fields (base page at +8, end
   plus reserve pages at +0x10, reserve pages at +0x18). Returns the stack base
   (after the leading guard), as the SDK expects. */
typedef struct { uint64_t key, base, end, next; } AsAlloc;
static AsAlloc g_as[8];
static void nx_alloc_space(Ctx *c) {
  uint64_t th = c->x[0], size = c->x[1], align = c->x[2] ? c->x[2] : 0x1000;
  AsAlloc *a = NULL;
  for (int i = 0; i < 8; i++) if (g_as[i].key == th) { a = &g_as[i]; break; }
  if (!a) {
    for (int i = 0; i < 8; i++) if (!g_as[i].key) {
      uint64_t base = nx_ld64(c, th + 8) << 12;
      uint64_t endp = nx_ld64(c, th + 0x10) << 12;
      uint64_t resv = nx_ld64(c, th + 0x18) << 12;
      g_as[i].key = th;
      g_as[i].base = base;
      g_as[i].end = endp >= resv ? endp - resv : base;
      g_as[i].next = base + resv;
      a = &g_as[i];
      break;
    }
  }
  if (!a) { c->x[0] = 0; return; }
  if (align < 0x1000) align = 0x1000;
  uint64_t resv = nx_ld64(c, th + 0x18) << 12;
  uint64_t need = size + 2 * resv;
  uint64_t cand = (a->next + align - 1) & ~(align - 1);
  if (cand + need > a->end) {
    static unsigned af; if (af++ < 8) fprintf(stderr, "[as] AllocateSpace exhausted base=%#llx end=%#llx next=%#llx size=%#llx\n",
                                               (unsigned long long)a->base, (unsigned long long)a->end,
                                               (unsigned long long)a->next, (unsigned long long)size);
    c->x[0] = 0; return;
  }
  a->next = cand + need;
  c->x[0] = cand + resv;
  { static unsigned al; if (al++ < 16) fprintf(stderr, "[as] AllocateSpace size=%#llx -> %#llx\n",
                                               (unsigned long long)size, (unsigned long long)c->x[0]); }
}
static uint64_t g_rng;
static void nx_rng_u64(Ctx *c) {
  uint64_t x = g_rng;
  if (!x) x = g_rng = nx_read_counter() * 0x9E3779B97F4A7C15ull ^ 0x5DEECE66Dull;
  x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
  g_rng = x;
  c->x[0] = x * 2685821657736338717ull;
  { static unsigned rl; if (rl++ < 8) fprintf(stderr, "[rng] %#llx\n", (unsigned long long)c->x[0]); }
}
static void ret1(Ctx *c) { c->x[0] = 1; }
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
static void stack_info(Ctx *c) {
  if (c->x[0]) nx_st64(c, c->x[0], 0);
  if (c->x[1]) nx_st64(c, c->x[1], 0);
  c->x[0] = 0;
}
static void write0_bool(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }
static void pctl_flags(Ctx *c) { if (c->x[0]) nx_st8(c, c->x[0], 0); c->x[0] = 0; }

#define SDK(a) (0x04000000ull + (a))
extern void nx_fs_query_rom_cache(Ctx *);
extern void nx_fs_query_aoc_cache(Ctx *);
extern void nx_fs_mount_rom(Ctx *);
extern void nx_fs_mount_aoc(Ctx *);
extern void nx_fs_can_mount(Ctx *);
extern void nx_fs_commit(Ctx *);
extern void nx_fs_mount_vfs(Ctx *);
extern void nx_fs_unmount(Ctx *);
extern void nx_fs_mount_save(Ctx *);
extern void nx_fs_is_mounted(Ctx *);
extern void nx_fs_open(Ctx *);
extern void nx_fs_get_size(Ctx *);
extern void nx_fs_read(Ctx *);
extern void nx_fs_read_out(Ctx *);
extern void nx_fs_read_opt(Ctx *);
extern void nx_fs_read_opt_out(Ctx *);
extern void nx_fs_write(Ctx *);
extern void nx_fs_set_size(Ctx *);
extern void nx_fs_flush(Ctx *);
extern void nx_fs_close(Ctx *);
extern void nx_fs_entry_type(Ctx *);
extern void nx_fs_create_file(Ctx *);
extern void nx_fs_delete_file(Ctx *);
extern void nx_fs_rename_file(Ctx *);
extern void nx_fs_create_dir(Ctx *);
extern void nx_fs_delete_dir(Ctx *);
extern void nx_fs_open_dir(Ctx *);
extern void nx_fs_read_dir(Ctx *);
extern void nx_fs_close_dir(Ctx *);
extern void nx_fs_dir_count(Ctx *);
extern void nx_fs_space(Ctx *);
extern void nx_fs_is_save_existing(Ctx *);
extern void nx_fs_is_save_existing_bool(Ctx *);
extern void nx_fs_save_data_size(Ctx *);
extern void nx_fs_save_data_size_max(Ctx *);
extern void nx_fs_ok(Ctx *);
extern void nx_fs_noop_out0(Ctx *);
extern void nx_fs_allocator(Ctx *);
extern void nx_fs_fs_context_get(Ctx *);
extern void nx_fs_fs_context_set(Ctx *);

extern void nx_vi_initialize(Ctx *);
extern void nx_vi_finalize(Ctx *);
extern void nx_vi_open_default_display(Ctx *);
extern void nx_vi_create_layer(Ctx *);
extern void nx_vi_get_native_window(Ctx *);
extern void nx_vi_scaling_mode(Ctx *);
extern void nx_vi_ok(Ctx *);
extern void nx_vi_vsync_event(Ctx *);

extern void nx_hid_ok(Ctx *);
extern void nx_hid_initialize_npad(Ctx *);
extern void nx_hid_style(Ctx *);
extern void nx_hid_npad_states(Ctx *);
extern void nx_hid_zero_out(Ctx *);

extern void nx_nvn_bootstrap(Ctx *);
extern int nx_nvn_call(Ctx *c, uint64_t a);

extern void nx_account_initialize(Ctx *);
extern void nx_account_open_preselected(Ctx *);
extern void nx_account_get_user_id(Ctx *);
extern void nx_account_list_users(Ctx *);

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
  { SDK(0x2ba410), ret1 },      /* nn::lm logging shim (bypass) */
  { SDK(0x1814c0), ret0 },      /* diag::InitializeApplicationAbortObserver (optional) */
  { SDK(0x3245f0), stack_info },/* os::GetCurrentStackInfo (debug info only) */
  { SDK(0x2122d0), nx_fs_query_rom_cache }, { SDK(0x2123f0), nx_fs_query_rom_cache },
  { SDK(0x212510), nx_fs_query_rom_cache },
  { SDK(0x2264e0), nx_fs_query_aoc_cache },
  { SDK(0x212640), nx_fs_mount_rom }, { SDK(0x2127d0), nx_fs_mount_rom },
  { SDK(0x212960), nx_fs_mount_rom },
  { SDK(0x226710), nx_fs_mount_aoc },
  { SDK(0x212b00), nx_fs_can_mount }, { SDK(0x212ba0), nx_fs_can_mount },
  { SDK(0x212c50), nx_fs_can_mount },
  { SDK(0x1f2700), nx_fs_open },
  { SDK(0x1f15a0), nx_fs_get_size }, { SDK(0x1f0f50), nx_fs_close },
  { SDK(0x1f11a0), nx_fs_read }, { SDK(0x1f11d0), nx_fs_read_out },
  { SDK(0x1f0fe0), nx_fs_read_opt }, { SDK(0x1f1100), nx_fs_read_opt_out },
  { SDK(0x1f1270), nx_fs_write }, { SDK(0x1f14a0), nx_fs_set_size },
  { SDK(0x1f13b0), nx_fs_flush },
  { SDK(0x1f2550), nx_fs_entry_type },
  { SDK(0x1f17b0), nx_fs_create_file }, { SDK(0x1f4400), nx_fs_create_file },
  { SDK(0x1f17d0), nx_fs_delete_file }, { SDK(0x1f1ff0), nx_fs_rename_file },
  { SDK(0x1f1970), nx_fs_create_dir }, { SDK(0x1f1cb0), nx_fs_delete_dir },
  { SDK(0x1f45c0), nx_fs_space },
  { SDK(0x1f2a10), nx_fs_open_dir }, { SDK(0x1f0da0), nx_fs_read_dir },
  { SDK(0x1f0d10), nx_fs_close_dir }, { SDK(0x1f0eb0), nx_fs_dir_count },
  { SDK(0x1f2c30), nx_fs_commit }, { SDK(0x1f2e00), nx_fs_commit },
  { SDK(0x1f2de0), nx_fs_commit },
  { SDK(0x1f07d0), nx_fs_unmount },
  { SDK(0x213ba0), nx_fs_mount_vfs },  /* MountTemporaryStorage */
  { SDK(0x2284d0), nx_fs_mount_save }, { SDK(0x228510), nx_fs_mount_save },
  { SDK(0x228550), nx_fs_mount_save },
  { SDK(0x213680), nx_fs_mount_save }, { SDK(0x2137a0), nx_fs_mount_save },
  { SDK(0x2138f0), nx_fs_mount_save }, { SDK(0x214330), nx_fs_mount_save },
  { SDK(0x2147c0), nx_fs_mount_save },
  { SDK(0x213cd0), nx_fs_mount_vfs }, { SDK(0x213e00), nx_fs_mount_vfs },
  { SDK(0x213f40), nx_fs_mount_vfs }, { SDK(0x214190), nx_fs_mount_vfs },
  { SDK(0x216280), nx_fs_ok }, { SDK(0x2164c0), nx_fs_ok },
  { SDK(0x2164f0), nx_fs_ok }, { SDK(0x228c50), nx_fs_ok },
  { SDK(0x218680), nx_fs_ok }, { SDK(0x218980), nx_fs_noop_out0 },
  { SDK(0x218ae0), nx_fs_ok }, { SDK(0x218ce0), nx_fs_ok },
  { SDK(0x228590), nx_fs_is_save_existing_bool }, { SDK(0x228610), nx_fs_is_save_existing },
  { SDK(0x228730), nx_fs_is_save_existing }, { SDK(0x2287c0), nx_fs_is_save_existing },
  { SDK(0x2288f0), nx_fs_ok },       /* EnsureSaveData */
  { SDK(0x228b00), nx_fs_save_data_size },
  { SDK(0x216990), nx_fs_ok }, { SDK(0x2289f0), nx_fs_ok }, /* ExtendSaveData */
  { SDK(0x20feb0), nx_fs_allocator }, { SDK(0x211080), nx_fs_ok },
  { SDK(0x1e6900), nx_fs_fs_context_get }, { SDK(0x1e6980), nx_fs_fs_context_set },
  /* nn::vi: display/compositor is host-owned; objects are static. */
  { SDK(0x3a39b0), nx_vi_initialize }, { SDK(0x3a44b0), nx_vi_finalize },
  { SDK(0x3a42d0), nx_vi_initialize }, { SDK(0x3a48d0), nx_vi_finalize },
  { SDK(0x3aaa20), nx_vi_open_default_display }, { SDK(0x3aaa40), nx_vi_open_default_display },
  { SDK(0x3add80), nx_vi_create_layer }, { SDK(0x3addd0), nx_vi_create_layer },
  { SDK(0x3addf0), nx_vi_create_layer }, { SDK(0x3ae2f0), nx_vi_create_layer },
  { SDK(0x3ae620), nx_vi_create_layer },
  { SDK(0x3ae260), nx_vi_get_native_window },
  { SDK(0x3ae1b0), nx_vi_scaling_mode }, { SDK(0x3ae1c0), nx_vi_ok },
  { SDK(0x3ae340), nx_vi_ok }, { SDK(0x3ae3c0), nx_vi_ok }, { SDK(0x3ae440), nx_vi_ok },
  { SDK(0x3ae540), nx_vi_ok }, { SDK(0x3ae5b0), nx_vi_ok }, { SDK(0x3ae680), nx_vi_ok },
  { SDK(0x3ae6f0), nx_vi_ok },
  { SDK(0x3ab140), nx_vi_ok }, { SDK(0x3ab220), nx_vi_ok }, { SDK(0x3aa8f0), nx_vi_ok },
  { SDK(0x3aad10), nx_vi_vsync_event }, { SDK(0x3ab3e0), nx_vi_vsync_event },
  { SDK(0x3ab290), nx_vi_vsync_event }, { SDK(0x3ab4a0), nx_vi_vsync_event },
  /* nn::hid: one host controller, no shared memory / motion hardware. */
  { SDK(0x246c30), nx_hid_initialize_npad },
  { SDK(0x246d70), nx_hid_ok }, { SDK(0x246c80), nx_hid_ok },
  { SDK(0x246e10), nx_hid_style },
  { SDK(0x247bc0), nx_hid_npad_states }, { SDK(0x247c80), nx_hid_npad_states },
  { SDK(0x2482f0), nx_hid_npad_states }, { SDK(0x2483b0), nx_hid_npad_states },
  { SDK(0x248470), nx_hid_npad_states },
  { SDK(0x248010), nx_hid_ok }, { SDK(0x247ef0), nx_hid_ok },
  { SDK(0x24c570), nx_hid_ok }, { SDK(0x24c460), nx_hid_ok },
  { SDK(0x24c4a0), nx_hid_ok },
  { SDK(0x2497e0), nx_hid_ok }, { SDK(0x249780), nx_hid_ok },
  { SDK(0x249d30), nx_hid_ok }, { SDK(0x249bf0), nx_hid_ok },
  { SDK(0x243970), nx_hid_ok }, { SDK(0x2439c0), nx_hid_ok },
  { SDK(0x243a10), nx_hid_ok }, { SDK(0x243a30), nx_hid_ok },
  { SDK(0x243a80), nx_hid_ok }, { SDK(0x243b30), nx_hid_ok },
  { SDK(0x25b430), nx_hid_ok },
  /* NVN: take over nvnBootstrapLoader (sdk); entries live in the reserved range. */
  { SDK(0x442460), nx_nvn_bootstrap },
  /* nn::account: one local user. */
  { SDK(0x3b1f0), nx_account_initialize },
  { SDK(0x3c170), nx_account_open_preselected },
  { SDK(0x3c360), nx_account_get_user_id },
  { SDK(0x3b6e0), nx_account_list_users },
  /* nn::os system events: host-side wakeups are immediate for bring-up (vsync
     pacing and real event objects arrive with the frame loop). */
  { SDK(0x325b60), ret0 }, { SDK(0x325be0), ret0 },
  { SDK(0x32c250), nx_rng_u64 },  /* RngManager::GenerateRandomU64: host entropy */
  { SDK(0x32c0b0), nx_alloc_space }, /* AddressSpaceAllocator::AllocateSpace */
  { SDK(0x32c1b0), nx_check_guard }, /* AddressSpaceAllocator::CheckGuardSpace */
  { SDK(0x780d0), nx_aoc_list },     /* nn::aoc::ListAddOnContent: no add-ons */
  { SDK(0x325ba0), ret1 }, { SDK(0x325b20), ret0 },
  { SDK(0x322c80), ret0 },      /* oe::SetResumeNotificationEnabled */
  { SDK(0x322c20), ret0 },      /* oe::GetCurrentFocusState */
  { SDK(0x322ce0), ret0 },      /* oe::SetOperationModeChangedNotificationEnabled */
  { SDK(0x322d40), ret0 },      /* oe::SetPerformanceModeChangedNotificationEnabled */
  { SDK(0x322e70), ret0 },      /* oe::TryPopLaunchParameter */
  { SDK(0x51c10), ret0 }, /* _ZN2nn2am23GetApplicationFunctionsEv */
  { SDK(0x51c60), ret0 }, /* _ZN2nn2am24GetAppletCommonFunctionsEv */
  { SDK(0x51cb0), ret0 }, /* _ZN2nn2am20GetSystemAppletProxyEv */
  { SDK(0x51d00), ret0 }, /* _ZN2nn2am20GetHomeMenuFunctionsEv */
  { SDK(0x51d50), ret0 }, /* _ZN2nn2am24GetGlobalStateControllerEv */
  { SDK(0x51da0), ret0 }, /* _ZN2nn2am21GetApplicationCreatorEv */
  { SDK(0x51df0), ret0 }, /* _ZN2nn2am21GetLibraryAppletProxyEv */
  { SDK(0x51e40), ret0 }, /* _ZN2nn2am28GetLibraryAppletSelfAccessorEv */
  { SDK(0x51e90), ret0 }, /* _ZN2nn2am21GetOverlayAppletProxyEv */
  { SDK(0x51ee0), ret0 }, /* _ZN2nn2am19GetOverlayFunctionsEv */
  { SDK(0x51f30), ret0 }, /* _ZN2nn2am19GetApplicationProxyEv */
  { SDK(0x51f80), ret0 }, /* _ZN2nn2am23GetLibraryAppletCreatorEv */
  { SDK(0x51fd0), ret0 }, /* _ZN2nn2am27GetProcessWindingControllerEv */
  { SDK(0x52020), ret0 }, /* _ZN2nn2am20GetCommonStateGetterEv */
  { SDK(0x52070), ret0 }, /* _ZN2nn2am17GetSelfControllerEv */
  { SDK(0x520c0), ret0 }, /* _ZN2nn2am18GetAudioControllerEv */
  { SDK(0x52110), ret0 }, /* _ZN2nn2am20GetDisplayControllerEv */
  { SDK(0x52160), ret0 }, /* _ZN2nn2am19GetWindowControllerEv */
  { SDK(0x521b0), ret0 }, /* _ZN2nn2am17GetDebugFunctionsEv */
  { SDK(0x52200), ret0 }, /* _ZN2nn2am26IsInitializedAsApplicationEv */
  { SDK(0x52260), ret0 }, /* _ZN2nn2am27IsInitializedAsSystemAppletEv */
  { SDK(0x522c0), ret0 }, /* _ZN2nn2am28IsInitializedAsLibraryAppletEv */
  { SDK(0x52320), ret0 }, /* _ZN2nn2am28IsInitializedAsOverlayAppletEv */
  { SDK(0x52380), ret0 }, /* _ZN2nn2am26InitializeCommonInterfacesEPNS0_7service21IStackableAppletProxyE */
  { SDK(0x52920), ret0 }, /* _ZN2nn2am24FinalizeCommonInterfacesEv */
  { SDK(0x52b80), ret0 }, /* _ZN2nn2am32InitializeSystemAppletInterfacesEv */
  { SDK(0x533d0), ret0 }, /* _ZN2nn2am30FinalizeSystemAppletInterfacesEv */
  { SDK(0x535e0), ret0 }, /* _ZN2nn2am24SetLibraryAppletResolverEPFvvE */
  { SDK(0x535f0), ret0 }, /* _ZN2nn2am35InvokeWithSelfLibraryCreatorEnabledEPFvvE */
  { SDK(0x53770), ret0 }, /* _ZN2nn2am33InitializeLibraryAppletInterfacesEPKNS0_15AppletAttributeE */
  { SDK(0x53fc0), ret0 }, /* _ZN2nn2am31FinalizeLibraryAppletInterfacesEv */
  { SDK(0x54190), ret0 }, /* _ZN2nn2am33InitializeOverlayAppletInterfacesEv */
  { SDK(0x54890), ret0 }, /* _ZN2nn2am31FinalizeOverlayAppletInterfacesEv */
  { SDK(0x54e00), ret0 }, /* _ZN2nn2am37InitializeSystemApplicationInterfacesEv */
  { SDK(0x55440), ret0 }, /* _ZN2nn2am35FinalizeSystemApplicationInterfacesEv */
  { SDK(0x55530), ret0 }, /* _ZN2nn2am36CreateSystemAppletControllerForDebugEv */
  { SDK(0x55740), ret0 }, /* _ZN2nn2am28CreateDebugFunctionsForDebugEv */
  { SDK(0x7b5f0), ret0 }, /* _ZN2nn6applet21SetOnAddLibraryAppletEPFvNS0_19LibraryAppletHandleEE */
  { SDK(0x7b600), ret0 }, /* _ZN2nn6applet24SetOnRemoveLibraryAppletEPFvNS0_19LibraryAppletHandleEE */
  { SDK(0x7b610), ret0 }, /* _ZN2nn6applet28SetCreatingSelfLibraryAppletEb */
  { SDK(0x7b620), ret0 }, /* _ZN2nn6applet19CreateLibraryAppletEPNS0_19LibraryAppletHandleENS0_8AppletIdENS0_ */
  { SDK(0x7b700), ret0 }, /* _ZN2nn6applet36CreateLibraryAppletHandleOnUnwindingENS_2sf13SharedPointerINS_2am */
  { SDK(0x7bad0), ret0 }, /* _ZN2nn6applet18GetLibraryAppletIdENS0_19LibraryAppletHandleE */
  { SDK(0x7bae0), ret0 }, /* _ZN2nn6applet20GetLibraryAppletModeENS0_19LibraryAppletHandleE */
  { SDK(0x7baf0), ret0 }, /* _ZN2nn6applet25SetStartLibraryAppletHookEPFbNS_2sf13SharedPointerINS_2am7service */
  { SDK(0x7bb00), ret0 }, /* _ZN2nn6applet18StartLibraryAppletENS0_19LibraryAppletHandleEPv */
  { SDK(0x7bc10), ret0 }, /* _ZN2nn6applet29StartLibraryAppletImmediatelyENS0_19LibraryAppletHandleEPv */
  { SDK(0x7be30), ret0 }, /* _ZN2nn6applet17JumpLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7bf30), ret0 }, /* _ZN2nn6applet25GetLibraryAppletExitEventENS0_19LibraryAppletHandleE */
  { SDK(0x7bf40), ret0 }, /* _ZN2nn6applet24RequestExitLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7bf90), ret0 }, /* _ZN2nn6applet35RequestExitLibraryAppletOrTerminateEPNS_2am7service15IAppletAcces */
  { SDK(0x7c0b0), ret0 }, /* _ZN2nn6applet42RequestExitLibraryAppletAndWaitOrTerminateENS0_19LibraryAppletHan */
  { SDK(0x7c0c0), ret0 }, /* _ZN2nn6applet31RequestExitLibraryAppletAndWaitENS0_19LibraryAppletHandleE */
  { SDK(0x7c0d0), ret0 }, /* _ZN2nn6applet21JoinLibraryAppletImplENS0_19LibraryAppletHandleE */
  { SDK(0x7c170), ret0 }, /* _ZN2nn6applet26GetLibraryAppletExitReasonENS0_19LibraryAppletHandleE */
  { SDK(0x7c180), ret0 }, /* _ZN2nn6applet17JoinLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7c250), ret0 }, /* _ZN2nn6applet18CloseLibraryAppletENS0_19LibraryAppletHandleE */
  { SDK(0x7c2b0), ret0 }, /* _ZN2nn6applet15PushToInChannelENS0_19LibraryAppletHandleENS0_13StorageHandleE */
  { SDK(0x7c350), ret0 }, /* _ZN2nn6applet26PushToInteractiveInChannelENS0_19LibraryAppletHandleENS0_13Storag */
  { SDK(0x7c3f0), ret0 }, /* _ZN2nn6applet20TryPopFromOutChannelEPNS0_13StorageHandleENS0_19LibraryAppletHand */
  { SDK(0x7c4b0), ret0 }, /* _ZN2nn6applet31TryPopFromInteractiveOutChannelEPNS0_13StorageHandleENS0_19Librar */
  { SDK(0x7c570), ret0 }, /* _ZN2nn6applet36GetPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE */
  { SDK(0x7c630), ret0 }, /* _ZN2nn6applet37WaitPopFromInteractiveOutChannelEventENS0_19LibraryAppletHandleE */
  { SDK(0x7c780), ret0 }, /* _ZN2nn6applet28TakeScreenShotOfCallerAppletEv */
  { SDK(0x7c7b0), ret0 }, /* _ZN2nn6applet49TakeScreenShotOfOwnLayerIntoLastApplicationBufferEb */
  { SDK(0x7c7f0), ret0 }, /* _ZN2nn6applet48TakeScreenShotOfOwnLayerIntoLastForegroundBufferEb */
  { SDK(0x7c830), ret0 }, /* _ZN2nn6applet46TakeScreenShotOfOwnLayerIntoCallerAppletBufferEb */
  { SDK(0x7c870), ret0 }, /* _ZN2nn6applet57TakeScreenShotOfOwnLayerIntoCallerAppletBufferImmediatelyEb */
  { SDK(0x7c8b0), ret0 }, /* _ZN2nn6applet30GetIndirectLayerConsumerHandleENS0_19LibraryAppletHandleE */
  { SDK(0x7c8c0), ret0 }, /* _ZN2nn6applet41SetOutOfFocusApplicationSuspendingEnabledENS0_19LibraryAppletHand */
  { SDK(0x7c920), ret0 }, /* _ZN2nn6applet26GetDesirableKeyboardLayoutEPj */
  { SDK(0x7ce80), ret0 }, /* _ZN2nn6applet23CreateLibraryAppletSelfENS_2sf13SharedPointerINS_2am7service26ILi */
  { SDK(0x7cf10), ret0 }, /* _ZN2nn6applet22CloseLibraryAppletSelfENS0_23LibraryAppletSelfHandleE */
  { SDK(0x7cf80), ret0 }, /* _ZN2nn6applet16UnpopToInChannelENS0_23LibraryAppletSelfHandleENS0_13StorageHandl */
  { SDK(0x7d020), ret0 }, /* _ZN2nn6applet19TryPopFromInChannelEPNS0_13StorageHandleENS0_23LibraryAppletSelfH */
  { SDK(0x7d0e0), ret0 }, /* _ZN2nn6applet30TryPopFromInteractiveInChannelEPNS0_13StorageHandleENS0_23Library */
  { SDK(0x7d1a0), ret0 }, /* _ZN2nn6applet35GetPopFromInteractiveInChannelEventENS0_23LibraryAppletSelfHandle */
  { SDK(0x7d260), ret0 }, /* _ZN2nn6applet16PushToOutChannelENS0_23LibraryAppletSelfHandleENS0_13StorageHandl */
  { SDK(0x7d300), ret0 }, /* _ZN2nn6applet27PushToInteractiveOutChannelENS0_23LibraryAppletSelfHandleENS0_13S */
  { SDK(0x7d3a0), ret0 }, /* _ZN2nn6applet18PushToContextStackENS0_23LibraryAppletSelfHandleENS0_13StorageHan */
  { SDK(0x7d440), ret0 }, /* _ZN2nn6applet22TryPopFromContextStackEPNS0_13StorageHandleENS0_23LibraryAppletSe */
  { SDK(0x7d500), ret0 }, /* _ZN2nn6applet30GetIndirectLayerProducerHandleENS0_23LibraryAppletSelfHandleE */
  { SDK(0x7d570), ret0 }, /* _ZN2nn6applet13CreateStorageEPNS0_13StorageHandleEm */
  { SDK(0x7d5f0), ret0 }, /* _ZN2nn6applet18CreateLargeStorageEPNS0_13StorageHandleEPvmb */
  { SDK(0x7d700), ret0 }, /* _ZN2nn6applet21CreateTransferStorageEPNS0_13StorageHandleEPvm */
  { SDK(0x7d810), ret0 }, /* _ZN2nn6applet14ReleaseStorageENS0_13StorageHandleE */
  { SDK(0x7d820), ret0 }, /* _ZN2nn6applet14GetStorageSizeENS0_13StorageHandleE */
  { SDK(0x7d8d0), ret0 }, /* _ZN2nn6applet14WriteToStorageENS0_13StorageHandleElPKvm */
  { SDK(0x7d9c0), ret0 }, /* _ZN2nn6applet15ReadFromStorageENS0_13StorageHandleElPvm */
  { SDK(0x7dab0), ret0 }, /* _ZN2nn6applet16MapHandleStorageEPPvPmNS0_13StorageHandleE */
  { SDK(0x7dd60), ret0 }, /* _ZN2nn6applet18UnmapHandleStorageENS0_13StorageHandleE */
  { SDK(0x7dee0), ret0 }, /* _ZN2nn6applet37TryPopFromApplicationParameterChannelEPNS0_13StorageHandleENS0_19 */
  { SDK(0x7dfa0), ret0 }, /* _ZN2nn6applet28RequestToRelaunchApplicationENS0_13StorageHandleE */
  { SDK(0x7dfb0), ret0 }, /* _ZN2nn6applet26RequestToLaunchApplicationENS_3ncm13ApplicationIdENS0_13StorageHa */
  { SDK(0x7e0a0), ret0 }, /* _ZN2nn6applet34RequestToLaunchApplicationForQuestENS_3ncm13ApplicationIdENS0_13S */
  { SDK(0x7e170), ret0 }, /* _ZN2nn6applet26SetDesirableKeyboardLayoutEj */
  { SDK(0x7e230), ret0 }, /* _ZN2nn6applet14RestartProgramENS0_13StorageHandleE */
  { SDK(0x7e330), ret0 }, /* _ZN2nn6applet14ExecuteProgramEhNS0_13StorageHandleE */
  { SDK(0x7e3c0), ret0 }, /* _ZN2nn6applet41JumpToSubApplicationProgramForDevelopmentENS_3ncm13ApplicationIdE */
  { SDK(0x7e400), ret0 }, /* _ZN2nn6applet26PushToSystemGeneralChannelENS0_13StorageHandleE */
  { SDK(0x7e4a0), ret0 }, /* _ZN2nn6applet19BeginVrModeInternalEv */
  { SDK(0x7e500), ret0 }, /* _ZN2nn6applet17EndVrModeInternalEv */
  { SDK(0x7e560), ret0 }, /* _ZN2nn6applet35OverrideAutoSleepTimeAndDimmingTimeEiiii */
  { SDK(0x7e5e0), ret0 }, /* _ZN2nn6applet21SetMediaPlaybackStateEb */
  { SDK(0x7e640), ret0 }, /* _ZN2nn6applet26SetInputDetectionSourceSetEj */
  { SDK(0x7e6a0), ret0 }, /* _ZN2nn6applet29BeginAutoSleepDisabledSectionEv */
  { SDK(0x7e720), ret0 }, /* _ZN2nn6applet27EndAutoSleepDisabledSectionEv */
  { SDK(0x7e7b0), ret0 }, /* _ZN2nn6applet19IsAutoSleepDisabledEv */
  { SDK(0x7e820), ret0 }, /* _ZN2nn6applet23SetWirelessPriorityModeENS0_20WirelessPriorityModeE */
  { SDK(0x321760), ret0 }, /* _ZN2nn2oe10InitializeEv */
  { SDK(0x3217b0), ret0 }, /* _ZN2nn2oe35BeginBlockingHomeButtonShortPressedENS_8TimeSpanE */
  { SDK(0x321810), ret0 }, /* _ZN2nn2oe35BeginBlockingHomeButtonShortPressedEv */
  { SDK(0x321870), ret0 }, /* _ZN2nn2oe33EndBlockingHomeButtonShortPressedEv */
  { SDK(0x3218c0), ret0 }, /* _ZN2nn2oe23BeginBlockingHomeButtonEv */
  { SDK(0x321920), ret0 }, /* _ZN2nn2oe21EndBlockingHomeButtonEv */
  { SDK(0x3219d0), ret0 }, /* _ZN2nn2oe20NotifyRunningForTestEv */
  { SDK(0x321a30), ret0 }, /* _ZN2nn2oe38BeginHandlingCaptureButtonShortPressedEv */
  { SDK(0x321a90), ret0 }, /* _ZN2nn2oe36EndHandlingCaptureButtonShortPressedEv */
  { SDK(0x321af0), ret0 }, /* _ZN2nn2oe28RequestToRelaunchApplicationEv */
  { SDK(0x321b00), ret0 }, /* _ZN2nn2oe23SetWirelessPriorityModeENS0_20WirelessPriorityModeE */
  { SDK(0x321b40), ret0 }, /* _ZN2nn2oe28GetLaunchStorageInfoForDebugEPNS0_25LaunchStorageInfoForDebugE */
  { SDK(0x321c20), ret0 }, /* _ZN2nn2oe34EnableAllThreadDumpOnCrashForDebugEb */
  { SDK(0x321c80), ret0 }, /* _ZN2nn2oe27GetDefaultDisplayResolutionEPiS1_ */
  { SDK(0x321cf0), ret0 }, /* _ZN2nn2oe38GetDefaultDisplayResolutionChangeEventEPNS_2os11SystemEventE */
  { SDK(0x321d90), ret0 }, /* _ZN2nn2oe26GetHdcpAuthenticationStateEv */
  { SDK(0x321df0), ret0 }, /* _ZN2nn2oe37GetHdcpAuthenticationStateChangeEventEPNS_2os11SystemEventE */
  { SDK(0x321e90), ret0 }, /* _ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb */
  { SDK(0x321ef0), ret0 }, /* _ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb */
  { SDK(0x321f50), ret0 }, /* _ZN2nn2oe37IsUserInactivityDetectionTimeExtendedEv */
  { SDK(0x321fb0), ret0 }, /* _ZN2nn2oe43GetUserInactivityDetectionTimeExtensionModeEv */
  { SDK(0x322030), ret0 }, /* _ZN2nn2oe18ReportUserIsActiveEv */
  { SDK(0x322080), ret0 }, /* _ZN2nn2oe26ReportUserIsActiveInternalEv */
  { SDK(0x3220d0), ret0 }, /* _ZN2nn2oe25BeginMediaPlaybackSectionEv */
  { SDK(0x322150), ret0 }, /* _ZN2nn2oe23EndMediaPlaybackSectionEv */
  { SDK(0x3221e0), ret0 }, /* _ZN2nn2oe29BeginAutoSleepDisabledSectionEv */
  { SDK(0x3221f0), ret0 }, /* _ZN2nn2oe27EndAutoSleepDisabledSectionEv */
  { SDK(0x322200), ret0 }, /* _ZN2nn2oe19IsAutoSleepDisabledEv */
  { SDK(0x322220), ret0 }, /* _ZN2nn2oe24IsInStoreDemoModeEnabledEv */
  { SDK(0x322230), ret0 }, /* _ZN2nn2oe27SetPerformanceConfigurationEi */
  { SDK(0x322260), ret0 }, /* _ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi */
  { SDK(0x3223c0), ret0 }, /* _ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE */
  { SDK(0x322500), ret0 }, /* _ZN2nn2oe21IsCpuOverclockEnabledEv */
  { SDK(0x322510), ret0 }, /* _ZN2nn2oe16InitializeAppletEv */
  { SDK(0x3226d0), ret0 }, /* _ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE */
  { SDK(0x322840), ret0 }, /* _ZN2nn2oe22GetNotificationMessageEv */
  { SDK(0x3229b0), ret0 }, /* _ZN2nn2oe21SetExpectedThemeColorENS0_14ThemeColorTypeE */
  { SDK(0x3229f0), ret0 }, /* _ZN2nn2oe30SetExpectedThemeColorForSystemENS0_14ThemeColorTypeE */
  { SDK(0x322a00), ret0 }, /* _ZN2nn2oe21GetExpectedThemeColorEv */
  { SDK(0x322a10), ret0 }, /* _ZN2nn2oe20GetDefaultThemeColorEv */
  { SDK(0x322a20), ret0 }, /* _ZN2nn2oe22PopNotificationMessageEv */
  { SDK(0x322aa0), ret0 }, /* _ZN2nn2oe25TryPopNotificationMessageEPj */
  { SDK(0x322b40), ret0 }, /* _ZN2nn2oe27GetNotificationMessageEventEv */
  { SDK(0x322b50), ret0 }, /* _ZN2nn2oe28SetFocusHandlingModeForDebugEbbbb */
  { SDK(0x322f20), ret0 }, /* _ZN2nn2oe31EnterExitRequestHandlingSectionEv */
  { SDK(0x322fa0), ret0 }, /* _ZN2nn2oe31LeaveExitRequestHandlingSectionEv */
  { SDK(0x323020), ret0 }, /* _ZN2nn2oe15ExitApplicationEv */
  { SDK(0x323090), ret0 }, /* _ZN2nn2oe41ExitApplicationAndGoBackToInStoreDemoMenuEv */
  { SDK(0x323160), ret0 }, /* _ZN2nn2oe25GetProgramTotalActiveTimeEv */
  { SDK(0x3232d0), ret0 }, /* _ZN2nn2oe17GetDisplayVersionEPNS0_14DisplayVersionE */
  { SDK(0x323330), ret0 }, /* _ZN2nn2oe13GetRegionCodeEv */
  { SDK(0x323360), ret0 }, /* _ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE */
  { SDK(0x3233c0), ret0 }, /* _ZN2nn2oe17RequestToShutdownEv */
  { SDK(0x323420), ret0 }, /* _ZN2nn2oe15RequestToRebootEv */
  { SDK(0x323480), ret0 }, /* _ZN2nn2oe23EnableGamePlayRecordingEPvm */
  { SDK(0x323580), ret0 }, /* _ZN2nn2oe28IsGamePlayRecordingSupportedEv */
  { SDK(0x3235e0), ret0 }, /* _ZN2nn2oe24RestartGamePlayRecordingEv */
  { SDK(0x323640), ret0 }, /* _ZN2nn2oe15EnableRecordingEv */
  { SDK(0x3236a0), ret0 }, /* _ZN2nn2oe22PauseGamePlayRecordingEv */
  { SDK(0x323700), ret0 }, /* _ZN2nn2oe16DisableRecordingEv */
  { SDK(0x323760), ret0 }, /* _ZN2nn2oe30RequestToSaveRecordingForDebugEv */
  { SDK(0x3237b0), ret0 }, /* _ZN2nn2oe29SaveGamePlayRecordingForDebugENS_8TimeSpanE */
  { SDK(0x3238c0), ret0 }, /* _ZN2nn2oe17DisableScreenShotEv */
  { SDK(0x323930), ret0 }, /* _ZN2nn2oe16EnableScreenShotEv */
  { SDK(0x3239a0), ret0 }, /* _ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE */
  { SDK(0x323a10), ret0 }, /* _ZN2nn2oe29SetScreenShotImageOrientationENS_5album16ImageOrientationE */
  { SDK(0x323a80), ret0 }, /* _ZN2nn2oe30InitializeCopyrightFrameBufferEPvm */
  { SDK(0x323b70), ret0 }, /* _ZN2nn2oe17SetCopyrightImageEPKvmiiiiNS0_16WindowOriginModeE */
  { SDK(0x323c10), ret0 }, /* _ZN2nn2oe22SetCopyrightVisibilityEb */
  { SDK(0x323c70), ret0 }, /* _ZN2nn2oe33EnableAlbumImageTakenNotificationEv */
  { SDK(0x323cd0), ret0 }, /* _ZN2nn2oe34DisableAlbumImageTakenNotificationEv */
  { SDK(0x323d30), ret0 }, /* _ZN2nn2oe21SwitchLcdBacklightOffEv */
  { SDK(0x323d90), ret0 }, /* _ZN2nn2oe20SwitchLcdBacklightOnEv */
  { SDK(0x323df0), ret0 }, /* _ZN2nn2oe17EnableCrashReportEv */
  { SDK(0x323e50), ret0 }, /* _ZN2nn2oe18DisableCrashReportEv */
  { SDK(0x323eb0), ret0 }, /* _ZN2nn2oe14RestartProgramEPKvm */
  { SDK(0x323fc0), ret0 }, /* _ZN2nn2oe14ExecuteProgramEiPKvm */
  { SDK(0x324060), ret0 }, /* _ZN2nn2oe30JumpToSubProgramForDevelopmentENS_13ApplicationIdEPKvm */
  { SDK(0x3240b0), ret0 }, /* _ZN2nn2oe27SetTvPowerStateMatchingModeENS0_24TvPowerStateMatchingModeE */
  { SDK(0x324110), ret0 }, /* _ZN2nn2oe30PerformHomeButtonShortPressingEv */
  { SDK(0x324170), ret0 }, /* _ZN2nn2oe29PerformHomeButtonLongPressingEv */
  { SDK(0x3241d0), ret0 }, /* _ZN2nn2oe33PerformCaptureButtonShortPressingEv */
  { SDK(0x324230), ret0 }, /* _ZN2nn2oe32PerformCaptureButtonLongPressingEv */
  { SDK(0xbbfde0), ret0 }, /* _ZN2nn2am12g_InterfacesE */
  { SDK(0xc1e300), ret0 }, /* _ZN2nn2am22g_AppletResourceUserIdE */
};

static int ov_cmp(const void *x, const void *y) {
  uint64_t a = ((const Ov *)x)->a, b = ((const Ov *)y)->a;
  return (a > b) - (a < b);
}

int nx_override(Ctx *c, uint64_t a) {
  static Ov sorted[sizeof ovs / sizeof ovs[0]];
  static int ready;
  unsigned n = (unsigned)(sizeof ovs / sizeof ovs[0]);
  if (!ready) {
    memcpy(sorted, ovs, sizeof ovs);
    qsort(sorted, n, sizeof sorted[0], ov_cmp);
    ready = 1;
  }
  unsigned lo = 0, hi = n;
  while (lo < hi) {
    unsigned m = (lo + hi) / 2;
    if (sorted[m].a < a) lo = m + 1;
    else if (sorted[m].a > a) hi = m;
    else { sorted[m].f(c); return 1; }
  }
  return nx_nvn_call(c, a);
}
