# Upstream pins and toolchain

## Reference projects (MIT; read locally, never committed with game data)

| Project | Path | Commit |
|---|---|---|
| MacNativeGames | `https://github.com/InvincibleLink/MacNativeGames` | `ac58a96086a0d50e1efb593921e4e689fb730d5f` |
| NX2Apple | `https://github.com/LNPANDY/NX2Apple` | `ded56f36fae498d323e522009651541ba73547f3` |
| nxnative engine (inside NX2Apple) | `https://github.com/LNPANDY/NX2Apple/tree/3ee065bf66f79f94205dcc85496c9c0f64c337ee/engine` | `3ee065bf66f79f94205dcc85496c9c0f64c337ee` |

Vendored files will be copied under `third_party/<name>/` with their `LICENSE` and an
`UPSTREAM.md` recording URL, commit, copied paths and local patches.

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
