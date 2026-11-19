# Roadmap

Acceptance for the project: a scripted Chrome session boots **Breath of the Wild 1.6.0**,
reaches the **Great Plateau**, runs **10 minutes** without a crash, accepts
gamepad/keyboard input, plays audio, saves/loads, at **≥5–10 fps**, with screenshots and
logs retained as evidence. No game data or keys in the repository.

| Round | Goal | Done when |
|---|---|---|
| **R0** | Bootstrap, toolchain, go/no-go spikes | emsdk/cmake/ninja/naga/Playwright set up; **3.5 GB memory + pthreads + SIMD** wasm runs; **WebGPU triangle** renders; Playwright captures both; commit `r0-bootstrap` |
| **R1** | Data & loader model | BOTW artifacts imported and verified; NSO/ELF parsed (segments, symbols, relocs); guest layout printout; RomFS index served and read through the blocking Range bridge |
| **R2** | Lifter core + differential tests | Integer/branch/load-store/atomic lifting, then FP/NEON; Unicorn differential ≥99.9%; browser runs a lifted AArch64 fixture |
| **R3** | Loader + SVC skeleton | Modules mapped/relocated/resolved; TLS; initial SVCs; execute to `nn::init::Start`; first unsupported service reported with guest PC |
| **R4** | HLE breadth → NVN init | fs/romfs, settings, account, applet, hid, time, audio init, IPC; `nninitStartup` completes; NVN device/window created |
| **R5** | WebGPU MVP + shader MVP | clear/triangle present on canvas; one Maxwell shader through SPIR-V→WGSL; Playwright captures it |
| **R6** | NVN breadth → title screen | textures/deswizzle/BC, passes, draws, samplers; shader seed batch-translated; BOTW title screen renders |
| **R7** | First playable scene | New game → Great Plateau; ≥5 fps; 10-minute soak; no fatal |
| **R8** | Audio, input, saves | AudioWorklet sound, Gamepad/keyboard movement, OPFS save/load round-trip |
| **R9** | Performance | ≥10 fps in the plateau, faster boot, no regressions |
| **R10** | Hardening + TOTK groundwork | deterministic CI, docs, upstream sync; TOTK 1.2.1 feasibility report |

## Go/no-go checkpoints

- **G0 (R0):** 4 GB memory + threads + WebGPU usable in Chrome under COOP/COEP.
- **G1 (R2):** lifter passes the differential corpus; wasm fixture runs.
- **G2 (R5):** NVN triangle renders and one BOTW shader translates to WGSL.
- **G3 (R4/R6):** BOTW reaches NVN init and then the title screen without traps.
- **G4 (R7):** plateau reachable, stable 10 min, ≥5 fps.
- **G5 (R9):** ≥10 fps target, or documented 5–10 fps settings.

If a checkpoint fails, stop and redesign the affected subsystem; do not accumulate work
on an unsound base.
