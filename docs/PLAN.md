# NxWeb — Switch games in the browser via WebAssembly

## Context

`NxWeb` is empty. The user wants Switch games compiled to WebAssembly and playable in a desktop browser, using two local projects as references:

- **MacNativeGames** (`https://github.com/InvincibleLink/MacNativeGames`, MIT) — static native ports: the game's ARM64 code is executed directly on Apple silicon after a build-time rewrite; Horizon OS services are reimplemented in C; NVN graphics are recorded and replayed on Metal 4; Maxwell shaders go through the vendored Ryujinx translator to SPIR-V then MSL.
- **NX2Apple** (`https://github.com/LNPANDY/NX2Apple`, MIT) — a launcher + the `nxnative` engine with the same architecture, a broader 94-game HLE/profile set.

Neither project contains a CPU emulator and neither has a WebAssembly/browser path. A browser cannot execute the game's ARM64 natively, so NxWeb must add the missing layer: **AOT AArch64 → C → wasm execution**, a **WebGPU NVN backend**, and web replacements for Apple frameworks. Everything else (extraction/verification tooling, HLE service logic, NVN command recording, texture decoding, shader translation) can be reused under MIT with attribution.

### Confirmed decisions

| Topic | Decision |
|---|---|
| First target | **Breath of the Wild 1.6.0** (dump present; MacNativeGames-supported). TOTK 1.2.1 is phase 2. |
| Acceptance | Boot → title → **first playable scene (Great Plateau)**, stable 10 min, gamepad/keyboard, audio, save/load, **≥5–10 fps**, verified automatically. |
| Browser | **Chrome/Edge desktop first** (WebGPU, SharedArrayBuffer/threads, COOP/COEP). Safari/Firefox later. |
| Reuse | Vendor the MIT sources (HLE, NVN recording, texture decode, shader tools) with attribution, pinned upstream commit, and a patch set. |

### Assets already on this machine (do not commit)

- Dumps/keys: `.../Games/GameResource/The Legend of Zelda Breath of the Wild[1.6.0].xci`, `.../Games/prod.keys`.
- **Verified BOTW 1.6.0 build artifacts** in `.../Games/Build/BotW_build/totk/` — original ExeFS (`main`, `sdk`, `subsdk0`), ELF+syms (`extracted/botw160/elf/`), 14 GB `romfs.bin`, 15.6k translated shader variants, shader seed corpus, shared fonts.
- Shader cache: `~/Library/Application Support/MacNativeGames/BotW/shader-cache/` (mostly Metal, 12 `.spv`).
- Tools: Xcode 27.1, Apple clang 21, Node 24, npm 11, Python 3.12, dotnet 10.0.403, cargo/rustc, brew, Chrome, Playwright Chromium. Missing: emsdk/Emscripten, modern CMake/Ninja, Python `capstone`/`unicorn`, `naga`.

BOTW's guest pool is **0xCD500000 (3.25 GB)** and all guest memory is accounted inside it, so a **wasm32 4 GB linear memory** is sufficient (no memory64 requirement, avoiding the threads+memory64 uncertainty).

---

## Recommended architecture

```text
offline (Mac, native)                          browser (Chrome/Edge)
┌──────────────────────────────┐              ┌──────────────────────────────────┐
│ extract + verify (reuse MNG) │              │  main.js / worker.js             │
│ NSO/ELF parse, symbols, reloc│              │  canvas + WebGPU device          │
│ AArch64 → C lifter (Capstone)│──wasm/data──▶│  wasm runtime (emcc, pthreads)   │
│ shader: Maxwell→SPIR-V       │              │   ├─ lifted guest functions      │
│   (Ryujinx .NET) → WGSL      │              │   ├─ software MMU (guest VAs)    │
│   (naga) + reflection        │              │   ├─ SVC / IPC / HLE services    │
│ texture/descriptor metadata  │              │   ├─ NVN recording + WebGPU replay│
└──────────────────────────────┘              │   └─ WebAudio / Gamepad / OPFS   │
                                              └──────────────────────────────────┘
        RomFS (14 GB) served from local disk via HTTP Range + blocking fetch bridge
```

### 1. CPU execution (the new core)

**AOT ARM64→C lifter**, modeled on the MIT `x86recomp` lifter (`windows_games/ra2/third_party/x86recomp/ARCHITECTURE.md`, `tools/lifter/`), with no runtime decoding in the shipping path:

- Input: unpatched ELF/NSO modules (`extracted/botw160/elf/*.elf`) with symbols and relocations.
- Output: C functions `void fn_<va>(Cpu *c)`, one per guest function, split into compilation units. A dispatcher maps guest address → function pointer.
- Semantics: exact integer flags (NZCV), all addressing modes, exclusives/atomics (CAS loops + fences), scalar FP/FPCR/NaN rules, and NEON via `<wasm_simd128.h>` (Emscripten SIMD) with a scalar fallback. `svc #n` → `hle_svc(c, n)`; `mrs/msr` (TPIDR, counters, x18) → guest-state helpers.
- Direct branches/calls → C control flow; indirect branches/returns → dispatcher; an unlifted target is a loud fatal with its guest PC (x86recomp rule). Add a small interpreter only if dynamically loaded code demands it (TOTK's `nn::ro`; BOTW does not).
- Differential testing: every lifted function is run against **Unicorn** on the original bytes with randomized registers/memory (the methodology already used by `games/totk/third_party/d2r/equiv.py`).
- Performance path: register caching, hot-function selection from interpreter/profiler traces, `-O2`, wasm SIMD; optional memory64 later.

**Guest memory model:** wasm32 linear memory as a physical arena, with a **compact guest layout chosen below 4 GB** so that guest VA == wasm offset (identity mapping) for modules, stack and heap. This is deliberate: the vendored HLE casts guest pointers (`(void *)(uintptr_t)x0`) in many places, and identity mapping keeps those valid without a mechanical rewrite. Only the **alias region** (used for `mach_vm_remap`-style virtual aliases) needs a 4 KiB page table mapping several guest pages onto one physical page; accesses to it go through `alias_ptr()` in the memory helpers and in the few HLE call sites. A larger heap or 5K mode can later switch to a non-identity layout. Bounds/alignment/atomic checks live in `mem.h`; guest faults report the guest PC.

**Threads:** Emscripten pthreads (`SharedArrayBuffer`, COOP/COEP). Each Horizon thread maps to a wasm thread; guest mutex/condvar/semaphore → pthread primitives; `svcWaitSynchronization` blocks naturally. Signal-based preemption is replaced by a cooperative yield at backward branches and atomic waits.

### 2. HLE / OS services

Vendor from MacNativeGames `games/totk/runtime/` (the BOTW 1.6.0 path already exists there):

- Keep nearly as-is: `ipc.c`, `fs_host.c`, `romfs.c`, `aoc_romfs.c`, `settings_service.c`, `time_host.c`, `account.c`, `applet_host.c`, `swkbd_host.c`, `game_patches*` (BOTW), `game_data.c`, `audio_renderer.c`/`audio_mixer.c`/effects (replace CoreAudio sink), `input.c` (replace GameController), `hle_*` helpers.
- Replace: `loader.c` (Mach-O/mach_vm) with a portable NSO/ELF loader; `threads.c` host bits (signals/preemption) with pthreads/yield; `services.c` memory reservations with the compact layout; all Apple framework includes. Because the low layout is identity-mapped, most guest-pointer casts in the service code survive the port; alias-region pointers get `alias_ptr()`.
- `nn::init::Start` (BOTW SDK 7.3.2, 4-argument form) is the guest entry; rtld is bypassed as in the native loader.

### 3. Graphics — NVN → WebGPU

- Reuse the NVN interface/record model: `gfx/nvn/hle_nvn.c`, `nvn_obj.h`, `nvn_protos.h`, `nvn_tex.c`, `nvn_dirty.*`, `nvn_fcount`, texture deswizzle + `nvn_bcdec.c`. Replace the asm thunks with a resolved import table. The interface layer already fails loudly on unimplemented calls, which drives incremental bring-up.
- Write a new **`nvn_wgpu.c`** replay backend (Emscripten `webgpu.h`/Dawn bindings, or a thin JS ABI if the bindings are immature) implementing: device/pools/window/queue/sync/events, command replay, render passes/draws, buffers/textures/samplers, texture views, clears, copies, pipeline creation, bind groups, present. Start with clear+present+one textured triangle, then grow against BOTW's call log.
- **Shaders offline**: run the vendored Ryujinx translator (`totk_xlate`, dotnet 10) over the BOTW shader corpus/seed and retain **SPIR-V**; convert SPIR-V → **WGSL** with `naga` (cargo). Emit reflection (bind group layouts, stage I/O) in WebGPU terms. Prebuild all variants (iOS-style, no runtime translation); a missing variant logs and skips the draw.
- WebGPU gaps to handle explicitly: BC textures (`texture-compression-bc`; decode fallback with `bcdec`), 3D textures/mip layers, and any geometry/transform-feedback usage found in the corpus.
- Present through a canvas in the worker (`OffscreenCanvas` transfer) or main thread; pacing via `requestAnimationFrame`/timestamp queries.

### 4. Audio / input / filesystem / video

- Audio: keep the audren renderer/mixer; replace the Core Audio sink with a ring buffer read by an **AudioWorklet** (SAB/Atomics). Defer movie decoding (WebCodecs later).
- Input: Gamepad API + keyboard mapping (Mirror `input_map.h`/`pad_apple.h`); forward state through shared memory.
- FS/saves: `fs_host.c`/`romfs.c` with a web VFS. RomFS (14 GB) is **served from the local dev server via HTTP Range**, read through a blocking bridge (fetch worker + `Atomics.wait`) in the game worker; saves/settings in **OPFS**.
- Video: defer; BOTW movies are non-blocking for the first-scene target.

---

## Repository layout

```
NxWeb/
  README.md  CLAUDE.md?  docs/{ARCHITECTURE,ROADMAP,ITERATIONS,RISKS,UPSTREAM}.md
  package.json  .gitignore  .vscode/{tasks.json,launch.json}
  tools/
    import_botw.py         # link/verify existing artifacts; regenerate via MNG scripts
    lifter/                # Python + Capstone: decode, lift, emit C, symbol/reloc model
    shader/                # xlate wrapper (SPIR-V kept), naga → WGSL, reflection merge
    sync_upstream.py       # copy MIT sources + record commit; apply patches/
    serve.py               # COOP/COEP static + Range server
    ci.py / test_round.py
  runtime/
    include/               # cpu.h mem.h guest.h hle.h nvn.h
    src/cpu/               # lifted dispatch, helpers, SIMD, atomics
    src/mem/               # software MMU, page table, aliases
    src/hle/               # vendored+adapted HLE services
    src/nvn/               # vendored recording + nvn_wgpu.c
    src/web/               # audio sink, input bridge, vfs
    CMakeLists.txt         # emcmake build
    web/{index.html,main.js,worker.js,audio-worklet.js,gpu.js}
  third_party/
    mng-runtime/           # MIT subset + UPSTREAM.md (commit) + patches/
    ryujinx-shader/        # MIT Maxwell translator
    bcdec/  stb_vorbis/ ...
  tests/
    guest/                 # AArch64 asm/C fixtures
    differential/          # Unicorn vs lifted C
    browser/               # Playwright specs + screenshot baselines
    soak/
  data/  build/  generated/ # gitignored
```

`.gitignore` must exclude: `data/`, `build/`, `generated/`, `*.nsp/xci/nro/nso`, `prod.keys`, shader caches, wasm binaries, screenshots that embed game content. Only kernel `prod.keys`, game files and assets the user owns are used locally; nothing is redistributed.

---

## Iteration rounds (each ends with a commit + ITERATIONS.md entry)

**R0 — Bootstrap & go/no-go (fast)**
Scaffold, `git init`, docs, install pinned emsdk + CMake/Ninja + `pip capstone unicorn` + `cargo install naga-cli`, COOP/COEP server, Playwright harness, VS Code tasks. Spikes:
1. wasm hello + 3.5 GB allocation + 4 pthreads + SIMD;
2. WebGPU triangle rendered by wasm;
3. Playwright screenshot/log capture in Chrome.
*Done when:* `npm test` proves all three; a VS Code task opens the page in Simple Browser.

**R1 — Data & loader model**
Import/verify the existing BOTW artifacts; parse NSO0/ELF, segments, symbols, imports, relocations; build the guest memory map; RomFS index + Range server + blocking fetch bridge.
*Done when:* browser prints module entry points/symbol counts and reads a RomFS file by path through the bridge.

**R2 — Lifter core + differential tests**
Implement integer/branch/load-store/atomic lifting, then FP/NEON. Randomized Unicorn differential tests (thousands of cases). Emit wasm via emcc and run fixtures in the browser.
*Done when:* ≥99.9% of generated test cases match Unicorn; browser runs a lifted guest program.

**R3 — Loader + SVC skeleton → SDK init**
Portable loader (map modules, resolve imports, relocations, TLS), dispatcher, initial SVCs (thread/sleep/time/memory/barrier), fault reporting with guest PC/backtrace.
*Done when:* BOTW modules load and execute to `nn::init::Start`, reaching the first unsupported service with a precise trace.

**R4 — HLE breadth → NVN init**
Port/adapt the service set BOTW touches: fs/romfs, settings, account, applet, hid, time, audio init, IPC. Keep unknown calls loud.
*Done when:* `nninitStartup` completes and the game creates an NVN device/window; log milestone committed.

**R5 — WebGPU MVP + shader MVP**
`nvn_wgpu.c` for device/pool/window/queue/present/clear; one known shader through Maxwell→SPIR-V→WGSL; reflection-driven bind groups; first real frame on canvas.
*Done when:* a guest-driven clear/triangle presents in Chrome and Playwright captures it.

**R6 — NVN breadth → title screen**
Textures/deswizzle/BC, render passes, draws, samplers, views; batch-translate the BOTW shader seed; pipeline cache. Iterate against `hle_nvn.c` failure names.
*Done when:* BOTW title screen renders; screenshot stored and visually compared against the native Mac reference.

**R7 — First playable scene**
New game → Great Plateau. Guest patches/heap tuning, missing services, timer/pacing, frame-step stubs needed for gameplay.
*Done when:* automated script enters the plateau, ≥5 fps, 10-minute soak with no crash/fatal.

**R8 — Audio, input, saves**
AudioWorklet output, Gamepad/keyboard, OPFS save/load, settings persistence.
*Done when:* sound + movement + save/reload verified by scripted e2e.

**R9 — Performance**
Hot-function AOT tuning, SIMD coverage, thread contention fixes, load-time and memory reduction.
*Done when:* ≥10 fps in the plateau, title-to-game time improved vs R7, no regressions.

**R10 — Hardening & phase 2 groundwork**
Deterministic CI, docs, upstream sync, TOTK 1.2.1 feasibility (NRO/nn::ro, 5 GB layout → memory64 or heap patches).

Each round's entry in `docs/ITERATIONS.md`: **Completed / Not completed / Next goal / Evidence (commands, logs, screenshots, commit)**.

### Autonomy protocol

- Start each round by appending its goal and planned tests to `docs/ITERATIONS.md`; finish it by recording the four fields above and committing.
- Commit at every green checkpoint and tag round boundaries (`r0-bootstrap`, `r1-data`, …); when a new problem appears, compare against the last tag (`git diff`, `git bisect`) instead of proceeding blindly. Revert a change that breaks a green test.
- Install missing dependencies autonomously (emsdk, brew packages, pip/cargo tools) and pin versions in `docs/UPSTREAM.md`; never wait for manual setup.
- Keep failures visible: no silent fallbacks for unimplemented SVC/NVN/shader; every missing item is logged with its identifier and guest PC so the next round can target it.
- Round is not done until its automated evidence exists; if a round stalls, record the blocker and the fallback path in ITERATIONS and move to the next independently testable sub-goal.

---

## Testing strategy (designed now, run every round)

1. **Differential CPU tests** (offline): Unicorn executes the original bytes; lifted C executes the same; compare X0–X30, SP, NZCV, V0–V31, memory, and fault behavior. Randomized + edge cases (NaN, signed overflow, exclusives, unaligned).
2. **Guest fixtures**: hand-written AArch64 programs for SVC, threads, atomics, SIMD, memory aliasing; run in browser.
3. **E2E browser tests** (Playwright/Chromium): launch server, load page, assert console markers (`module loaded`, `nn::init::Start`, `NVN device`, `first frame`, `title screen`, `in-game`), capture screenshots, fail on console errors/fatals; deterministic input scripts for menu/heap input recording.
4. **Visual regression**: baseline screenshots of the title and plateau; compare with tolerances (no game data in the repo — baselines live under `data/`, gitignored, with a note). Reference frames exist from the earlier native build (`BotW_build/logs/{startup,game-window}.png`); if the native app is rebuilt, its title screen and saves become the behavioural oracle for the wasm runtime.
5. **Soak**: 10-minute run with frame-rate, memory, and fatal counters; assert no crash and ≥ target fps.
6. **VS Code integration**: `.vscode/tasks.json` (`Install`, `Build`, `Serve`, `Test`), `launch.json` for Chrome, and a `Simple Browser` link task. Playwright is the automated driver; Simple Browser is the in-editor manual view of the same URL.
7. **Git discipline**: commit at each round boundary and before risky rewrites; tag rounds (`r0-bootstrap` …); `git diff`/`git bisect` used when a regression appears. Never commit game data/keys.

---

## Key risks and go/no-go checks

| Risk | Mitigation / checkpoint |
|---|---|
| 4 GB wasm memory insufficient | Verified pool is 3.25 GB; measure in R0/R3; fallback: heap caps + 4K/5K off, then memory64. |
| Threads + SAB + COOP/COEP in Chrome | R0 spike; game runs in a worker with `PROXY_TO_PTHREAD`. |
| Lifter correctness (NEON/flags) | Unicorn differential gate; fatal on unlifted targets; incremental instruction coverage. |
| AOT code size/build time | Reachability pruning, per-function C units, parallel compile, measure in R2; fallback: hot-function AOT + interpreter. |
| SPIR-V→WGSL coverage | Batch-run naga over the BOTW corpus in R5; log failures; skip draws; patch/fix translator output. |
| WebGPU feature gaps (BC, 3D tex, GS) | Feature detection + decode fallbacks; survey corpus. |
| 14 GB RomFS I/O | Range server + blocking fetch bridge; OPFS optional cache; never bundle. |
| HLE drift from upstream | `third_party/mng-runtime/UPSTREAM.md` + patches; sync tool. |
| Performance below 5 fps | AOT hot paths, SIMD, frame-step/profile evidence; acceptance allows 5–10 fps. |
| Legal/data hygiene | Only local user-owned dumps/keys; `.gitignore`; no game content committed. |

---

## Immediate first actions (R0, after approval)

1. `git init`, scaffold directories/docs, `.gitignore`, `package.json`.
2. Install pinned: emsdk (latest stable), CMake/Ninja (brew), `capstone`/`unicorn` (pip or venv), `naga-cli` (cargo). Record versions in `docs/UPSTREAM.md`.
3. Build the three R0 spikes (memory/threads/SIMD, WebGPU triangle, Playwright harness) and commit `r0-bootstrap`.
4. Begin R1 (artifact import + loader model); update `docs/ITERATIONS.md` at every boundary.

Verification of the whole plan is the R7 acceptance: a scripted Chrome session boots BOTW 1.6.0, reaches the Great Plateau, runs 10 minutes at ≥5 fps with input/audio/saves, with screenshots and logs retained as evidence.
