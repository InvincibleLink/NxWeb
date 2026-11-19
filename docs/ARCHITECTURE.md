# Architecture

## Goal

Run a Switch game (first: Breath of the Wild 1.6.0) in Chrome/Edge by compiling its
AArch64 code ahead of time to C and then to WebAssembly, reusing the Horizon HLE and NVN
layers from the MIT reference projects.

## Data flow

### Build time (native Mac, user-owned files only)

```
XCI/NSP + prod.keys
  └─ extract & verify (MacNativeGames scripts; BOTW 1.6.0 hashes)
      ├─ exefs/{main,sdk,subsdk0}  (+ ELF, symbols, relocations)
      ├─ romfs.bin + index.json (14 GB; never bundled)
      └─ shader corpus / seed
  └─ AArch64 lifter (Capstone) → C per module + dispatch table
  └─ Maxwell → SPIR-V (Ryujinx translator, .NET offline) → WGSL (naga) + reflection
  └─ emcc: runtime + lifted C → nxweb.wasm / nxweb.js
  └─ dist/: wasm, JS, WGSL, manifest, small tables
```

### Run time (browser)

```
main thread     DOM, canvas transfer, Gamepad polling, rAF pacing, AudioWorklet control
guest worker    wasm instance; lifted guest code; Ctx per guest thread;
                SVC/IPC/HLE; NVN command recording; blocking VFS bridge
render worker   WebGPU device, resource table, command replay, presentation
FS worker       HTTP Range / OPFS reads for the blocking VFS protocol
audio worklet   PCM ring buffer → speakers
```

## Key decisions

### CPU: AOT AArch64 → C → wasm

- Input is **unpatched** ELF/NSO (the native Apple rewrite is not used; SVC/TPIDR/x18 are
  handled by the runtime instead).
- Each guest function becomes `void f_<va>(Ctx *c)`. Direct calls/branches become C
  calls/`goto`; indirect branches use a dense guest-PC dispatch table keyed by module
  text address; an unlifted target traps loudly with its PC.
- Registers live in `Ctx`; the emitter caches hot registers in locals and spills at calls
  (AArch64 ABI: x0–x18/v0–v7 caller-saved, x19–x29 callee-saved).
- Integer flags (NZCV) are materialized lazily; exclusives become CAS loops + fences;
  scalar FP follows ARM rounding/NaN rules; NEON uses `<wasm_simd128.h>` with helpers.
- An interpreter fallback is added only for dynamic/unlifted code (TOTK `nn::ro`); BOTW
  does not need it for the first milestone.

### Memory: wasm32 4 GB, compact guest layout

- Guest VAs are chosen **below 4 GB** and identity-mapped into linear memory so guest
  pointers are valid C pointers for the vendored HLE (`(void *)(uintptr_t)x0`).
- A 4 KiB page table backs `MapMemory`/`MapPhysicalMemory`; the **alias region** maps
  several guest pages to one physical page (true aliasing is impossible in wasm).
- BOTW's application pool is 3.25 GB; all guest memory is accounted inside it.
- If measurement shows this does not fit, the fallback is memory64 or a reduced heap
  (handheld/low resolution); the C lifter is unchanged because addresses are `uint64_t`.

### Threads

- Emscripten pthreads with `SharedArrayBuffer` (COOP/COEP). Guest threads become wasm
  workers; guest mutex/condvar/event map to pthread primitives; `svcWaitSynchronization`
  blocks. Signal preemption is replaced by cooperative yield at SVCs/backward branches
  and spin-lock retry back-off.

### HLE

- Vendored from MacNativeGames `games/totk/runtime` (BOTW 1.6.0 path): `ipc.c`,
  `fs_host.c`, `romfs.c`, `aoc_romfs.c`, `settings_service.c`, `time_host.c`,
  `account.c`, `applet_host.c`, `swkbd_host.c`, `audio_*`, `input.c`, `game_patches*`.
- `loader.c`, `threads.c` host internals and Apple framework calls are replaced by
  portable equivalents; unknown services stay loud (identifier + guest PC).

### Graphics: NVN → WebGPU

- Reuse `hle_nvn.c`, `nvn_obj.h`, `nvn_protos.h`, texture deswizzle/BC decode.
- New `nvn_wgpu.c` + JS/TS replay backend: pools/buffers/textures/samplers, render
  passes, draws, copies, clears, sync/events, present.
- Shaders prebuilt offline: Ryujinx Maxwell → SPIR-V, `naga` → WGSL + reflection; missing
  variants log and skip the draw.

### Web platform

- RomFS: HTTP Range from the local server, read through a blocking bridge (fetch worker
  + `Atomics.wait`); saves/settings in OPFS.
- Audio: audren mixer → SAB ring → AudioWorklet.
- Input: Gamepad API + keyboard.
- Video: deferred (WebCodecs later); black fallback.

## Non-goals (for the BOTW milestone)

Online/network, amiibo, texture packs/mods, Mii/applet UI, haptics/motion, microphone,
multiplayer, Safari/Firefox-specific paths.
