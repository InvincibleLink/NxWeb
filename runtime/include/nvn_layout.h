// Altered compact footprint implementation, matching web/nvn-texture.js.
// Reference: NX2Apple engine dm/gfx/nvn/nvn_tex.c (MIT); GOB algorithm from
// deko3d (Copyright (C) 2018-2020 fincs, zlib). See third_party/nvn-layout/LICENSE.
// Sparse 64-KiB tile padding is not implemented in this shared layout subset.
#pragma once
#include <stdint.h>

typedef struct {
  uint32_t format, target, width, height, depth, levels, samples, flags, stride, pkg;
} NxNvnLayoutDesc;
typedef struct { uint64_t size, layer_size; uint32_t align, bpb; } NxNvnLayout;
typedef struct { unsigned bytes, width, height; } NxNvnBlock;

static inline NxNvnBlock nx_nvn_block(unsigned f) {
  static const unsigned char astc[14][2] = {{4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},
    {8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12}};
  if (f >= 0x79 && f <= 0x94) {
    unsigned k = (f - 0x79) % 14; return (NxNvnBlock){16, astc[k][0], astc[k][1]};
  }
  if (f >= 0x41 && f <= 0x50)
    return (NxNvnBlock){f <= 0x42 || f == 0x45 || f == 0x46 || f == 0x49 || f == 0x4a ? 8 : 16,4,4};
  static const unsigned char ranges[][3] = {
    {1,4,1},{5,9,2},{0xa,0xc,4},{0xd,0x10,2},{0x11,0x15,4},{0x16,0x18,8},
    {0x19,0x1c,3},{0x1d,0x21,6},{0x22,0x24,12},{0x25,0x28,4},{0x29,0x2d,8},
    {0x2e,0x30,16},{0x31,0x31,1},{0x32,0x32,2},{0x33,0x35,4},{0x36,0x36,8},
    {0x37,0x38,4},{0x39,0x3c,2},{0x3d,0x40,4},{0x51,0x52,1},{0x53,0x54,2},
    {0x55,0x56,4},{0x57,0x58,2},{0x59,0x5a,4},{0x5b,0x5c,8},{0x5d,0x5e,3},
    {0x5f,0x60,6},{0x61,0x62,12},{0x63,0x64,4},{0x65,0x66,8},{0x67,0x68,16},
    {0x69,0x6c,4},{0x6d,0x70,4},{0x71,0x75,8},{0x76,0x78,16},{0x95,0x98,2},{0x99,0x9c,4}};
  for (unsigned i = 0; i < sizeof ranges / sizeof *ranges; i++)
    if (f >= ranges[i][0] && f <= ranges[i][1]) return (NxNvnBlock){ranges[i][2],1,1};
  return (NxNvnBlock){0,1,1};
}
static inline uint64_t nx_nvn_div_up(uint64_t n, uint64_t d) { return (n + d - 1) / d; }
static inline uint64_t nx_nvn_mip(uint64_t n, unsigned l) { n >>= l; return n ? n : 1; }
static inline unsigned nx_nvn_pick_tile(uint64_t n) { return n >= 16 ? 4 : n >= 8 ? 3 : n >= 4 ? 2 : n >= 2 ? 1 : 0; }
static inline unsigned nx_nvn_adj_tile(unsigned shift, unsigned unit, uint64_t n) {
  while (shift && ((uint64_t)unit << (shift - 1)) >= n) shift--;
  return shift;
}
static inline uint64_t nx_nvn_layer_bytes(unsigned levels, unsigned dims, int layered,
    uint64_t w, uint64_t h, uint64_t z, unsigned sx, unsigned sy,
    unsigned th, unsigned td, NxNvnBlock b) {
  uint64_t bytes = 0;
  for (unsigned i = 0; i < levels; i++) {
    uint64_t wb = nx_nvn_div_up(nx_nvn_mip(w * sx, i), b.width) * b.bytes;
    uint64_t rows = dims >= 2 ? nx_nvn_div_up(nx_nvn_mip(h * sy, i), b.height) : 1;
    uint64_t slices = dims == 3 ? nx_nvn_mip(z, i) : 1;
    unsigned bh = nx_nvn_adj_tile(th, 8, rows), bd = nx_nvn_adj_tile(td, 1, slices);
    bytes += nx_nvn_div_up(wb, 64) * nx_nvn_div_up(nx_nvn_div_up(rows, 8), UINT64_C(1) << bh) *
      nx_nvn_div_up(slices, UINT64_C(1) << bd) * (UINT64_C(512) << (bh + bd));
  }
  if (layered) {
    unsigned bh = nx_nvn_adj_tile(th, 8, nx_nvn_div_up(h, b.height));
    unsigned bd = nx_nvn_adj_tile(td, 1, z);
    uint64_t align = UINT64_C(512) << (bh + bd);
    bytes = nx_nvn_div_up(bytes, align) * align;
  }
  return bytes;
}
static inline NxNvnLayout nx_nvn_layout(NxNvnLayoutDesc d) {
  NxNvnBlock b = nx_nvn_block(d.format);
  NxNvnLayout out = {0,0,512,b.bytes};
  if (!b.bytes) return out;
  if (d.target == 10) {
    out.size = out.layer_size = (uint64_t)b.bytes * d.width;
    out.align = b.bytes == 12 ? 4 : b.bytes; return out;
  }
  uint64_t w = d.width, h = d.height, z = d.depth ? d.depth : 1;
  unsigned dims = d.target == 2 ? 3 : 2; int layered = 0;
  if (d.target == 0) { dims = 1; h = z = 1; }
  else if (d.target == 3) { dims = 1; z = h ? h : 1; h = 1; layered = 1; }
  else if (d.target == 4 || d.target == 6 || d.target == 9) layered = 1;
  else if (d.target == 8) { z = 6; layered = 1; }
  else if (d.target != 2) z = 1;
  if (d.flags & 0x50) {
    out.align = d.flags & 0x40 ? 128 : 32;
    uint64_t stride = d.stride ? d.stride : nx_nvn_div_up(nx_nvn_div_up(w, b.width) * b.bytes, out.align) * out.align;
    out.size = out.layer_size = stride * h; return out;
  }
  unsigned sx = d.samples == 8 ? 4 : d.samples == 2 || d.samples == 4 ? 2 : 1;
  unsigned sy = d.samples == 4 || d.samples == 8 ? 2 : 1;
  unsigned th = 0, td = 0;
  if (d.pkg) {
    unsigned packed = (d.pkg - 1) & 0xff;
    th = dims >= 2 ? packed & 15 : 0; td = dims == 3 ? packed >> 4 : 0;
  } else if (dims == 2) {
    uint64_t rows = nx_nvn_div_up(h * sy, b.height);
    th = nx_nvn_pick_tile((rows + rows / 2) / 8);
  } else if (dims == 3) td = nx_nvn_pick_tile(z + z / 2);
  unsigned levels = d.levels ? d.levels : 1; if (levels > 16) levels = 16;
  uint64_t layer = nx_nvn_layer_bytes(levels,dims,layered,w,h,z,sx,sy,th,td,b);
  if ((d.flags & 0x200) && !d.pkg)
    layer = nx_nvn_layer_bytes(levels,dims,layered,w,h,z,sx,sy,0,0,b);
  out.layer_size = layer; out.size = layer * (layered ? z : 1);
  return out;
}
