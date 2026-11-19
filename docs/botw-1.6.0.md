# Breath of the Wild 1.6.0 — module facts

Measured from the local, verified extraction (`data/botw160`, imported by
`tools/import_botw.py`). No game content is stored in this repository.

## Containers

| Module | NSO image | Text end | ELF segments (VAs from 0) | Runtime-table symbols | Relocations | Init array |
|---|---|---|---|---|---|---|
| main | 47,603,712 B | `0x2129ba4` | text `0x0+0x2129ba4`, rodata `0x212a000+0x942dc8`, data `0x2a6d000+0x2f9000` | 480 | 211,961 | `0x2c87de0 +0x1f88` |
| sdk | 13,451,264 B | `0x52d880` | text `0x0+0x52d880`, rodata `0x52e000+0x682170`, data `0xbb1000+0x123000` | 25,091 | 31,667 | `0xc13648 +0x350` |
| subsdk0 | 7,458,816 B | `0x3732b0` | text `0x0+0x3732b0`, rodata `0x374000+0x25a900`, data `0x5cf000+0x14e000` | 11,520 | 19,175 | `0x600338 +0x160` |

- ELF files are `ET_DYN` (AArch64, entry 0); modules are position independent and the
  loader assigns bases.
- The ELFs have `.dynsym` but no `.symtab` and no `.eh_frame*` sections. The **NSO image**
  keeps `MOD0` and `eh_frame_hdr`.
- Function starts from `eh_frame_hdr` (using `d2r/nsoimg.func_starts`):
  **main 82,822**, **sdk 26,662**, **subsdk0 9,838** — 119,322 functions total.
- Guest entry symbol: `_ZN2nn4init5StartEmmPFvvES2_` (SDK 7.3.2, 4-argument form).
- The native build's `runtime-tables.bin` (`TOTKTAB1`, version `botw160`) provides
  208-byte module records, symbols, RELR/RELA relocations and native gates; it is a
  reference for our own loader (gates are not used).

## Proposed compact guest layout (wasm32, <4 GiB)

| Region | Guest VA | Size |
|---|---|---|
| main | `0x0100_0000` | ~`0x2e1_0000` (image + bss) |
| sdk | `0x0400_0000` | ~`0xd5_0000` |
| subsdk0 | `0x0500_0000` | ~`0x7a_0000` |
| guest stack | `0x1000_0000` | 256 MiB |
| application heap | `0x2000_0000` | up to 3.25 GiB (pool value reported to the game) |
| alias region | `0xF000_0000` | 256 MiB (page-table backed) |

All regions stay below `0x1_0000_0000`; the low heap/modules are identity-mapped into
wasm linear memory. The game's `GetInfo` responses will report this layout.

## Build artifacts available locally

- Extracted ExeFS, ELF, RomFS (`15,131,979,952` B, 41,052 files), DLC, shared fonts.
- Shader seed corpus and 15,631 translated variants (MSL today; SPIR-V will be
  regenerated for WGSL).
- Native reference screenshots: `BotW_build/logs/startup.png`, `game-window.png`.
