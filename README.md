# NxWeb

Run Nintendo Switch games in a desktop browser through **WebAssembly**, built on the
static-recompilation ideas of [MacNativeGames](https://github.com/InvincibleLink/MacNativeGames) and
[NX2Apple](https://github.com/LNPANDY/NX2Apple) (both MIT).

> Status: **R6 — title-screen bring-up**. BOTW reaches `nnMain`, NVN initialization
> and WebGPU draw replay in Chrome. Reflected uniform bindings are verified with
> synthetic pixel readback; the title screen and playable scene remain unverified. See
> [docs/ROADMAP.md](docs/ROADMAP.md) and [docs/ITERATIONS.md](docs/ITERATIONS.md).

## How it works

Neither reference project contains a CPU emulator: the game's own ARM64 code runs
natively on Apple silicon after a build-time rewrite. A browser cannot do that, so NxWeb
adds the missing pieces:

1. **Offline lifter** — AArch64 machine code (from the user's own NSO/ELF modules) is
   translated ahead of time to C, which Emscripten compiles to wasm.
2. **Web runtime** — wasm32 (4 GB), Emscripten pthreads, a compact guest address space
   with an alias page table, and the Horizon HLE services vendored from the MIT
   reference runtimes (filesystem/RomFS, threads, IPC, audio, input, settings).
3. **Graphics** — the NVN command recording layer is reused; a new **WebGPU** backend
   replays it. Maxwell shaders are translated offline (Ryujinx → SPIR-V → WGSL via naga).
4. **Web platform** — WebAudio AudioWorklet, Gamepad API, OPFS saves, and a blocking
   HTTP Range bridge for the multi-GB RomFS image.

## Legal

NxWeb ships **no game code, keys or assets**. You must own the games and dump them
yourself. Nothing under `data/` is committed. This is an independent, non-commercial
research project, not affiliated with Nintendo.

## Quick start (development)

```sh
./tools/bootstrap.sh      # installs emsdk, cmake, ninja, python deps, naga, npm deps
source ./tools/env.sh     # activates emsdk + venv
npm test                  # R0 go/no-go spikes in headless Chromium
npm run serve             # COOP/COEP server at http://localhost:8080
```

After updating an existing shader cache, refresh its constant-buffer reflection
without retranslating shaders:

```sh
python3 tools/shader/translate_wgsl.py --refresh-reflection
npx playwright test tests/browser/uniforms.spec.mjs
```

Then open `http://localhost:8080` in VS Code's **Simple Browser**
(`Tasks: Run Task → NxWeb: Open in Simple Browser`).

## Layout

```
tools/      bootstrap, lifter (Python/Capstone), shader pipeline, dev server
runtime/    wasm runtime (CPU helpers, HLE, NVN→WebGPU, web I/O) + CMake
third_party/ vendored MIT sources with pinned upstream commits
tests/      guest fixtures, Unicorn differential tests, Playwright e2e, soak
docs/       architecture, roadmap, iteration log, upstream pins
data/       local game data (gitignored)
```
