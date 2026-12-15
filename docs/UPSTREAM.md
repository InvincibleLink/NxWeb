# Upstream pins and toolchain

## Reference projects (MIT; read locally, never committed with game data)

| Project | Path | Commit |
|---|---|---|
| MacNativeGames | `https://github.com/InvincibleLink/MacNativeGames` | `ac58a96086a0d50e1efb593921e4e689fb730d5f` |
| NX2Apple | `https://github.com/LNPANDY/NX2Apple` | `ded56f36fae498d323e522009651541ba73547f3` |
| nxnative engine (inside NX2Apple) | `https://github.com/LNPANDY/NX2Apple/tree/3ee065bf66f79f94205dcc85496c9c0f64c337ee/engine` | `3ee065bf66f79f94205dcc85496c9c0f64c337ee` |

Vendored files will be copied under `third_party/<name>/` with their `LICENSE` and an
`UPSTREAM.md` recording URL, commit, copied paths and local patches.

## NVN depth comparison and clear arguments (2026-12-12)

The depth comparison values and bind/clear parameter types were checked in
MacNativeGames `shared/third_party/d2r_gfx/gfx/nvn/include/nvn.h` at
`b621c144156495949e5ecee8c26809073e345746` (NVNdepthFunc,
PFNNVNCOMMANDBUFFERBINDDEPTHSTENCILSTATEPROC and
PFNNVNCOMMANDBUFFERCLEARDEPTHSTENCILPROC). The packet extension,
ordered clear records and WebGPU pipeline mapping are local code.
The state bits follow the existing NxWeb descriptor setters.

## NVN view and texture-slot adaptations (2026-11-29)

- `runtime/include/nvn_view.h` and the view HLE in `runtime/src/nvn_hle.c`
  follow the compact 16-byte `view_t` layout and accessors in the pinned
  nxnative engine's `dm/gfx/nvn/{nvn_obj.h,hle_nvn.c}`. Local additions convert
  copied guest views into immutable descriptor snapshots and compare selected
  fields without depending on reserved bytes. Compatible 2D-family sampling
  views follow `nvn_mtl.m::tex_fit`: Maxwell sampling instructions carry their
  dimension independently; a single cube is a one-element cube array, and
  non-array 2D instructions read the first selected layer. 3D/2D is not bridged.
- Texture reflection slot decoding follows `TexSlot` in MacNativeGames
  `games/totk/tools/totk_xlate/Program.cs`, inspected at
  `f6260809f6dd8babe7d713be775301031152dc9f`: the low 14-bit texture word
  offset addresses NVN c2's combined (0x20) or separate (0x168) table.
  Local code preserves the decoded slot through binding renumbering and keeps
  legacy manifests readable. No game-derived files are copied into source.

## Translated shader support data (2026-11-29)

`runtime/web/gpu-support.js` follows the unit render-scale values in the pinned
engine's `nvn_mtl.m::support_buf`. It recognizes the generated WGSL schema and
uses its compact scalar-array layout (offset 84, stride 4, 73 floats), not the
native MSL layout (offset 192, stride 16). Unknown schemas keep the replay's
explicit unreflected-uniform accounting. Guest constant banks are separate.

## Texture allocation footprint (2026-11-29)

`runtime/include/nvn_layout.h` follows the common non-sparse GOB/mip/layer
layout already used by `runtime/web/nvn-texture.js` and the pinned engine's
`nvn_tex.c`. Builder/texture queries read copied guest state. The JS footprint
now includes physical MSAA sample width as well as height. Sparse 64 KiB tile
padding and CPU MSAA sample resolving remain incomplete. Provenance and
MIT/zlib notices are retained in `third_party/nvn-layout/`.

## NVN window identity and Acquire results (2026-11-29)

Copying the window builder's texture array follows the pinned engine's
`nvn_obj.h::win_builder_t` and `hle_nvn.c::nvnWindowBuilderSetTextures` /
`nvnWindowInitialize`. Local windows additionally freeze descriptor serials
for present identity. `include/nvn.h` defines Window/Queue Acquire SUCCESS=0
and NATIVE_ERROR=1; both paths now preserve those values. Vsync pacing and
other incomplete window operations are separate from this identity repair.

## Deferred texture writes (2026-11-29)

Deferred texel writes reuse the canonical view decoder and block-row format
conversion. The one-row 2D-array representation of NVN target 3 follows
`nvn_mtl.m::tex_desc` in the pinned engine; its layer count is the NVN height,
as in `nvn_tex.c::shape`. Local write-ring v2 stores an immutable descriptor
serial in the former padding word and publishes each complete slot by sequence.

## Explicit LOD sampling views (2026-11-29)

The bounded local analysis in `gpu-texture-lod.js` follows WGSL's
[`textureSampleLevel`](https://www.w3.org/TR/WGSL/#texturesamplelevel) and
WebGPU's [sampler LOD clamps](https://www.w3.org/TR/webgpu/#dom-gpusamplerdescriptor-lodminclamp).
It preserves the original base mip and shader LOD, including fractional
interpolation. Only fully accounted explicit samples with known literal or
canonical uploaded-uniform inputs can reduce the maximum view mip. Texture
queries or unrecognized data flow retain their original views. Sampler metadata
and copied UBO prefixes describe the actual host resources, so later guest
memory/state changes cannot change the analysis of an already uploaded buffer.

Sampler LOD maxima also bound implicit, biased and gradient sampling. The
sampling-only analysis accounts for every texture reference and uses the actual
cached sampler descriptor to limit the upper view mip, preserving the original
base. Texture queries, loads, aliases and unsupported sampler cases keep their
full views. Evaluated explicit LOD values and sampler upper bounds are reported
separately; neither path rewrites shader operands.

## Constant array-layer views (2026-11-30)

`gpu-texture-layer.js` conservatively unions literal and canonical uploaded-UBO
values from constant vertex varyings used by accounted fragment samples. Only
finite integral in-range values can reduce the upper array-layer count; the
original base layer and shader array index remain unchanged. Unknown writes,
pointer escapes, dynamic indices, queries and noncanonical layouts retain the
full view. The analysis uses the same owned GPU-upload bytes as LOD bounds.

## Inline uniform command data and 1D lookup storage (2026-11-29)

The local native backend's `hle_nvn.c::nvnCommandBufferUpdateUniformBuffer`
records exactly the update byte count (fifth argument), preserving source bytes
for ordered execution. C1 replay now retains draw-time inline buffer versions
with locally implemented shared pages; it does not import backend code or claim
complete deferred secondary-command semantics. Native `nvn_mtl.m::tex_desc`
represents NVN target 0 as height-one 2D because translated shaders sample it
through 2D declarations; target 3 uses the corresponding one-row 2D array.
Guest block-linear footprints retain their original 1D layout.

## Normalized 16-bit format capability boundary (2026-11-29)

The [WebGPU format capability table](https://www.w3.org/TR/webgpu/#texture-format-caps)
lists `rgba16unorm` behind `texture-formats-tier1` with the
`unfilterable-float` sample type. The local GPU confirms native attachment and
raw uploads, but rejects the replay's filtering texture binding. No production
mapping is enabled by the capability fixture; a filterable representation with
correct normalized rendering semantics remains required for NVN format 0x2a.

## Sampler object values (2026-11-30)

Local `nvn_obj.h` and `nvn.h` define compact sampler parameters fitting a
96-byte builder and a 48-byte sampler. The local implementation keeps a
40-byte parameter payload in guest storage (48-byte builder prefix including
device, 44-byte sampler including magic), so copying opaque objects preserves
values. This follows the native API behavior of initializing/registering from
object contents and reading back parameters; the host address table is not the
sampler value. Registration and replay parameter reads share the object lock.

## Toolchain (record exact versions after bootstrap)

| Tool | Version | Notes |
|---|---|---|
| Xcode / clang | 27.1 / Apple clang 21.0.0 | host only (extraction, shader tools) |
| Node / npm | 24.16.0 / 11.13.0 | Playwright, dev server |
| Python | 3.12.1 (system) | venv `.venv`; capstone, unicorn, lz4 |
| .NET SDK | 10.0.403 | offline Ryujinx shader translator |
| Rust / cargo | 1.99.1 | naga (SPIR-V → WGSL); pin Cargo.lock |
| Emscripten | _TBD_ | installed by `tools/bootstrap.sh` |
| CMake / Ninja | _TBD_ | brew; the Android-SDK 3.10/1.8 copies are too old |
| Playwright | _TBD_ | Chromium cached; system Chrome available |
| Chrome | system | WebGPU + SAB + COOP/COEP |

## Locking rules

- `tools/versions.env` holds the pinned versions used by bootstrap.
- Generated build outputs (`build/`, `generated/`, `data/`) are gitignored.
- Game files, `prod.keys`, extracted RomFS and shader caches never enter git.

## BC volume block-shadow feasibility (2026-11-30)

The synthetic `bc-volume-capabilities.spec.mjs` follows the pinned engine's
`nvn_mtl.m::{bcrt_view,bcrt_attach,bcrt_flush}` byte-preserving design: one
RGBA16_UINT pixel stores one eight-byte BC4 block. The GPU fixture performs
compressed slice → padded buffer → integer shadow → buffer → compressed slice
copies, including the final one-texel logical mip. The native render-target
backend is not yet ported. Volume creation requires the optional
[BC sliced-3D capability](https://www.w3.org/TR/webgpu/#texture-compression-bc-sliced-3d);
the fixture requests it with the base BC feature only when advertised.

## Thread heap investigation references (2026-12-05)

The public [sead Thread implementation](https://github.com/open-ead/sead/blob/master/modules/src/thread/nin/seadThreadNin.cpp) documents installing the Thread pointer in TLS before running the task. The public [PlacementMgr source](https://github.com/zeldaret/botw/blob/master/src/KingSystem/Map/mapPlacementMgr.cpp) identifies its DelegateThread construction and thread-heap argument. These are naming/control-flow references only; the inspected local 1.6.0 instructions and read-only snapshots determine actual layouts and behavior. No upstream game/decompilation source is copied into this repository.

## RomFS mount-cache contract (2026-12-05)

The public [sead FileDeviceMgr](https://github.com/open-ead/sead/blob/master/modules/src/filedevice/seadFileDeviceMgr.cpp) calls QueryMountRomCacheSize, allocates the reported bytes, and passes that allocation to MountRom. This is an API-flow reference, not a claim of matching binary layout. NxWeb's existing host index/Range backend does not use that guest buffer, so its query now reports zero required guest cache instead of an unused fixed 64 MiB. The implementation and synthetic regression are local; no upstream source is copied.

## Kernel TLS reservation (2026-12-06)

The [libnx SVC memory types](https://github.com/switchbrew/libnx/blob/master/nx/include/switch/kernel/svc.h) identify ThreadLocal as type 0x0c. QueryMemory uses that type for NxWeb's TLS reservation. Reservation addresses, bounded per-thread-slot pages and compile-time separation checks are local layout choices, validated against actual heap/window corruption and synthetic reuse tests; no kernel source is copied.

## Packed vertex input and stage interpolation (2026-12-06)

NVN vertex format 0x69 follows the pinned nxnative engine's `nvn_mtl.m::vfmt` mapping to signed normalized 10:10:10:2. The local WebGPU representation keeps the original stream prefix and appends decoded float fields; no native backend code is copied. Synthetic GPU fixtures verify signed endpoints, half-UV preservation, sparse source slots, indexed ranges and conversion-cache identity.

[Vulkan interface matching](https://docs.vulkan.org/spec/latest/chapters/interfaces.html#interfaces-matching) excludes interpolation decorations from ordinary matching, while [WGSL interpolation](https://www.w3.org/TR/WGSL/#interpolation) requires compatible vertex/fragment interpolation properties. Local linking follows the actual fragment input for a recognized matching location/type and changes only vertex-output attributes, preserving fragment code and shader operations. Unknown/mismatched interfaces remain explicit validation failures.

## BOTW thread core-affinity semantics (2026-12-12)

- `runtime/src/thread_core.{c,h}` reimplements core-id/mask validation from
  the local MIT MacNativeGames `shared/runtime/threads.c` BOTW path, inspected
  at commit `b621c144156495949e5ecee8c26809073e345746` (file SHA-256 `c6f9b92e0e8573ff9c1af2453eaf27e8b3e8d7c7f0992374c2aa6ffc1c7d39d8`).
- Preserve CreateThread's w5 core, the process-default core 0 and allowed mask 7,
  and distinct -1/-2/-3 SetThreadCoreMask semantics. Error results are
  InvalidCoreId `0xe201`, InvalidCombination `0xe801`, and InvalidHandle `0xe401`.
- No Darwin thread or virtual-core scheduling implementation is copied. This
  change models per-thread affinity and a stable allowed current core; execution
  serialization between guest threads sharing a core remains a separate concern.
