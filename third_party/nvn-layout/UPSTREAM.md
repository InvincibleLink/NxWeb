# Texture footprint reference

- Project: nxnative engine (https://github.com/LNPANDY/NX2Apple/tree/3ee065bf66f79f94205dcc85496c9c0f64c337ee/engine)
- Repository: See docs/UPSTREAM.md for the local reference pin.
- Pin: `3ee065bf66f79f94205dcc85496c9c0f64c337ee`
- Reference paths: `dm/gfx/nvn/nvn_tex.c`, `nvn_tex.h`, `hle_nvn.c`
- Algorithm origin: deko3d `source/dk_image.cpp`, Copyright (C) 2018-2020 fincs (zlib).

`runtime/include/nvn_layout.h` is an altered compact implementation, aligned
with this project's `runtime/web/nvn-texture.js`. It computes format/block,
GOB/mip/layer, packaged/minimal, linear and MSAA allocation footprints. It
does not implement the reference's sparse 64 KiB tile padding. The notices
are retained in LICENSE; no original source files or game data are vendored.
