// Turns NVN texture storage into WebGPU textures.
//
// The guest keeps textures in Tegra X1 block-linear memory: a GOB is 64 bytes x
// 8 rows, and GOBs are grouped into blocks of 2^tileH GOBs high by 2^tileD deep.
// The layout port below follows deko3d's dk_image.cpp (zlib) with NVN's tile
// height picking; the deswizzle formula is the public block-linear one.
//
// Everything here is host-side: `decodeTexture` walks the guest bytes and emits
// linear rows (or, for block-compressed formats, linear rows of blocks) that
// `uploadTexture` writes into a GPUTexture. Non-RGBA8 formats are converted in
// software; BC formats are uploaded compressed so WebGPU decodes them.

const ASTC = [[4, 4], [5, 4], [5, 5], [6, 5], [6, 6], [8, 5], [8, 6], [8, 8],
              [10, 5], [10, 6], [10, 8], [10, 10], [12, 10], [12, 12]];

/* NVNformat -> bytes per block, block width, block height. Mirrors fmt_of() in
   the reference nvn_tex.c. */
const FMT_RANGES = [
  [0x01, 0x04, 1], [0x05, 0x09, 2], [0x0a, 0x0c, 4], [0x0d, 0x10, 2],
  [0x11, 0x15, 4], [0x16, 0x18, 8], [0x19, 0x1c, 3], [0x1d, 0x21, 6],
  [0x22, 0x24, 12], [0x25, 0x28, 4], [0x29, 0x2d, 8], [0x2e, 0x30, 16],
  [0x31, 0x31, 1], [0x32, 0x32, 2], [0x33, 0x35, 4], [0x36, 0x36, 8],
  [0x37, 0x38, 4], [0x39, 0x3c, 2], [0x3d, 0x40, 4], [0x51, 0x52, 1],
  [0x53, 0x54, 2], [0x55, 0x56, 4], [0x57, 0x58, 2], [0x59, 0x5a, 4],
  [0x5b, 0x5c, 8], [0x5d, 0x5e, 3], [0x5f, 0x60, 6], [0x61, 0x62, 12],
  [0x63, 0x64, 4], [0x65, 0x66, 8], [0x67, 0x68, 16], [0x69, 0x6c, 4],
  [0x6d, 0x70, 4], [0x71, 0x75, 8], [0x76, 0x78, 16], [0x95, 0x98, 2],
  [0x99, 0x9c, 4],
];

export function fmtInfo(format) {
  if (format >= 0x79 && format <= 0x94) {
    const k = (format - 0x79) % 14;
    return { bpb: 16, bw: ASTC[k][0], bh: ASTC[k][1] };
  }
  if (format >= 0x41 && format <= 0x50) {
    const b8 = format <= 0x42 || format === 0x45 || format === 0x46 ||
               format === 0x49 || format === 0x4a;
    return { bpb: b8 ? 8 : 16, bw: 4, bh: 4 };
  }
  for (const [lo, hi, bpb] of FMT_RANGES)
    if (format >= lo && format <= hi) return { bpb, bw: 1, bh: 1 };
  return { bpb: 0, bw: 1, bh: 1 };
}

/* NVN storage format -> `{ kind, wgsl, block }`, or null when WebGPU cannot
   sample it. `kind` selects the software conversion in convertRow(); `block`
   means the bytes are already in the WebGPU compressed layout. */
export function formatBinding(format) {
  switch (format) {
    case 0x19: return { kind: 'rgb8', wgsl: 'rgba8unorm' };
    case 0x25: return { kind: 'rgba8', wgsl: 'rgba8unorm' };
    case 0x37: return { kind: 'rgbx8', wgsl: 'rgba8unorm-srgb' };
    case 0x38: return { kind: 'rgba8', wgsl: 'rgba8unorm-srgb' };
    case 0x6d: return { kind: 'rgbx8', wgsl: 'rgba8unorm' };
    case 0x29: return { kind: 'rgba16f', wgsl: 'rgba16float' };
    // Keep native UNORM bytes for CPU writes and exact attachment blending.
    // The replay checks device support before allocating this storage.
    case 0x2a: return { kind: 'copy', wgsl: 'rgba16unorm' };
    case 0x39: return { kind: 'rgba4', wgsl: 'rgba8unorm' };
    case 0x3b: return { kind: 'rgb5a1', wgsl: 'rgba8unorm' };
    case 0x3c: return { kind: 'rgb565', wgsl: 'rgba8unorm' };
    /* Keep RGB10A2 native: render targets sample it directly, and
       nvnTextureWriteTexels can then write raw texels with writeTexture. */
    case 0x3d: return { kind: 'copy', wgsl: 'rgb10a2unorm' };
    case 0x3e: return { kind: 'copy', wgsl: 'rgb10a2uint' };
    case 0x3f: return { kind: 'copy', wgsl: 'rg11b10ufloat' };
    case 0x40: return { kind: 'copy', wgsl: 'rgb9e5ufloat' };
    case 0x01: return { kind: 'copy', wgsl: 'r8unorm' };
    case 0x03: return { kind: 'copy', wgsl: 'r8uint' };
    case 0x04: return { kind: 'copy', wgsl: 'r8sint' };
    case 0x05: return { kind: 'copy', wgsl: 'r16float' };
    case 0x06: return { kind: 'r16', wgsl: 'r16float' };   /* unorm -> half */
    case 0x08: return { kind: 'copy', wgsl: 'r16uint' };
    case 0x09: return { kind: 'copy', wgsl: 'r16sint' };
    case 0x0a: return { kind: 'copy', wgsl: 'r32float' };
    case 0x0b: return { kind: 'copy', wgsl: 'r32uint' };
    case 0x0c: return { kind: 'copy', wgsl: 'r32sint' };
    case 0x0d: return { kind: 'copy', wgsl: 'rg8unorm' };
    case 0x0f: return { kind: 'copy', wgsl: 'rg8uint' };
    case 0x10: return { kind: 'copy', wgsl: 'rg8sint' };
    case 0x11: return { kind: 'copy', wgsl: 'rg16float' };
    case 0x16: return { kind: 'copy', wgsl: 'rg32float' };
    /* Sampled depth textures (shadow maps). WebGPU cannot bind depth formats as
       texture_2d<f32>, and r32float is not filterable, so expose both as
       r16float: D16 is a natural unorm16 -> half conversion, D32 is rounded to
       half (enough for shadow comparisons, the only consumer here). Render
       targets keep using depthFormat() below. */
    case 0x32: return { kind: 'r16', wgsl: 'r16float' };     /* depth16unorm */
    case 0x34: return { kind: 'f32r16', wgsl: 'r16float' };  /* depth32float */
    case 0x2e: return { kind: 'copy', wgsl: 'rgba32float' };
    case 0x2f: return { kind: 'copy', wgsl: 'rgba32uint' };
    case 0x30: return { kind: 'copy', wgsl: 'rgba32sint' };
    case 0x41: case 0x42: return { kind: 'raw', wgsl: 'bc1-rgba-unorm', block: true };
    case 0x43: return { kind: 'raw', wgsl: 'bc2-rgba-unorm', block: true };
    case 0x44: return { kind: 'raw', wgsl: 'bc3-rgba-unorm', block: true };
    case 0x45: case 0x46: return { kind: 'raw', wgsl: 'bc1-rgba-unorm-srgb', block: true };
    case 0x47: return { kind: 'raw', wgsl: 'bc2-rgba-unorm-srgb', block: true };
    case 0x48: return { kind: 'raw', wgsl: 'bc3-rgba-unorm-srgb', block: true };
    case 0x49: return { kind: 'raw', wgsl: 'bc4-r-unorm', block: true };
    case 0x4a: return { kind: 'raw', wgsl: 'bc4-r-snorm', block: true };
    case 0x4b: return { kind: 'raw', wgsl: 'bc5-rg-unorm', block: true };
    case 0x4c: return { kind: 'raw', wgsl: 'bc5-rg-snorm', block: true };
    case 0x4d: return { kind: 'raw', wgsl: 'bc7-rgba-unorm', block: true };
    case 0x4e: return { kind: 'raw', wgsl: 'bc7-rgba-unorm-srgb', block: true };
    case 0x4f: return { kind: 'raw', wgsl: 'bc6h-rgb-ufloat', block: true };
    case 0x50: return { kind: 'raw', wgsl: 'bc6h-rgb-float', block: true };
    default: return null;
  }
}

/* Depth/stencil formats WebGPU can attach (null when unsupported). */
export function depthFormat(format) {
  switch (format) {
    case 0x32: return 'depth16unorm';
    case 0x33: return 'depth24plus';
    case 0x34: return 'depth32float';
    case 0x35: return 'depth24plus-stencil8';
    default: return null;
  }
}

function mip(s, l) { s = Math.floor(s / (1 << l)); return s || 1; }
function blk(s, b) { return Math.ceil(s / b); }
function pickTile(gobs) { return gobs >= 16 ? 4 : gobs >= 8 ? 3 : gobs >= 4 ? 2 : gobs >= 2 ? 1 : 0; }
function adjTile(shift, unit, dim) {
  if (!shift) return 0;
  let x = unit * (1 << (shift - 1));
  if (x >= dim) while (--shift) { x >>= 1; if (x < dim) break; }
  return shift;
}
function samplesXY(s) {
  return s === 2 ? [2, 1] : s === 4 ? [2, 2] : s === 8 ? [4, 2] : [1, 1];
}

/* target -> { dpl, layered, w, h, z }. Mirrors shape() in nvn_tex.c. */
function shape(desc) {
  let dpl = 2, layered = false, w = desc.width, h = desc.height, z = desc.depth;
  switch (desc.target) {
    case 0: dpl = 1; h = 1; z = 1; break;
    case 3: dpl = 1; z = desc.height; h = 1; layered = true; break;
    case 2: dpl = 3; break;
    case 4: case 6: dpl = 2; layered = true; break;
    case 8: dpl = 2; z = 6; layered = true; break;
    case 9: dpl = 2; layered = true; break;
    default: dpl = 2; z = 1; break;
  }
  if (!z) z = 1;
  return { dpl, layered, w, h, z };
}

function levelOffset(desc, level, sh, tileH, tileD, fmt, sy) {
  let off = 0;
  for (let i = 0; i < level; i++) {
    const lw = blk(mip(sh.w, i), fmt.bw);
    const lh = sh.dpl >= 2 ? blk(mip(sh.h * sy, i), fmt.bh) : 1;
    const ld = sh.dpl >= 3 ? mip(sh.z, i) : 1;
    const lwb = lw * fmt.bpb;
    const th = adjTile(tileH, 8, lh), td = adjTile(tileD, 1, ld);
    const wg = Math.ceil(lwb / 64), hg = Math.ceil(lh / 8);
    const wt = wg, ht = Math.ceil(hg / (1 << th)), dt = Math.ceil(ld / (1 << td));
    off += wt * ht * dt * Math.pow(2, 9 + th + td);
  }
  return off;
}

function layerBytes(desc, sh, tileH, tileD, fmt, sy, levels) {
  let ls = levelOffset(desc, levels, sh, tileH, tileD, fmt, sy);
  if (sh.layered) {
    let th = tileH, td = tileD;
    const hh = blk(sh.h, fmt.bh);
    while (th && hh <= (8 << (th - 1))) th--;
    while (td && sh.z <= (1 << (td - 1))) td--;
    const align = Math.pow(2, th + td + 9);
    ls = Math.ceil(ls / align) * align;
  }
  return ls;
}

function isLinear(desc) { return (desc.flags & 0x50) !== 0; }

function linearStride(desc, fmt) {
  if (desc.stride) return desc.stride;
  const align = (desc.flags & 0x40) ? 128 : 32;
  const row = blk(desc.width, fmt.bw) * fmt.bpb;
  return Math.ceil(row / align) * align;
}

/* Full storage footprint. Level offsets are precomputed for deswizzling. */
export function texLayout(desc) {
  const fmt = fmtInfo(desc.format);
  const sh = shape(desc);
  const [sx, sy] = samplesXY(desc.samples || 1);
  sh.w *= sx; // MSAA samples occupy physical texels in both axes.
  const levels = Math.max(1, Math.min(desc.levels || 1, 16));
  const out = { bpb: fmt.bpb, bw: fmt.bw, bh: fmt.bh, dpl: sh.dpl,
                layered: sh.layered, w: sh.w, h: sh.h * sy, z: sh.z,
                layers: sh.layered ? sh.z : 1, levels, tileH: 0, tileD: 0,
                levelOffsets: [], size: 0, layerSize: 0, align: 512 };
  if (!fmt.bpb) return out;
  if (desc.target === 10) {                       /* BUFFER */
    out.layerSize = out.size = fmt.bpb * desc.width;
    out.align = fmt.bpb === 12 ? 4 : fmt.bpb;
    return out;
  }
  if (isLinear(desc)) {
    const stride = linearStride(desc, fmt);
    out.layerSize = out.size = stride * (sh.dpl >= 2 ? sh.h : 1);
    out.align = (desc.flags & 0x40) ? 128 : 32;
    return out;
  }
  let tileH = 0, tileD = 0;
  if (desc.pkg_block_h) {
    const pl = (desc.pkg_block_h - 1) & 0xff;
    if (sh.dpl >= 2) tileH = pl & 0xf;
    if (sh.dpl === 3) tileD = pl >> 4;
  } else if (sh.dpl === 2) {
    const ah = blk(sh.h * sy, fmt.bh);
    tileH = pickTile(Math.floor((ah + Math.floor(ah / 2)) / 8));
  } else if (sh.dpl === 3) {
    tileD = pickTile(sh.z + Math.floor(sh.z / 2));
  }
  let ls = layerBytes(desc, sh, tileH, tileD, fmt, sy, levels);
  if ((desc.flags & 0x200) && !desc.pkg_block_h) {
    const minimal = layerBytes(desc, sh, 0, 0, fmt, sy, levels);
    if (minimal !== ls) { tileH = tileD = 0; ls = minimal; }
  }
  for (let i = 0; i < levels; i++)
    out.levelOffsets.push(levelOffset(desc, i, sh, tileH, tileD, fmt, sy));
  out.tileH = tileH; out.tileD = tileD;
  out.layerSize = ls;
  out.size = sh.layered ? ls * sh.z : ls;
  return out;
}

/* Per-level block rows/slices and the tile sizes the deswizzle must use. */
export function levelGeom(desc, layout, level) {
  const sh = shape(desc);
  const fmt = fmtInfo(desc.format);
  if (!fmt.bpb || level >= layout.levels) return null;
  const oneD = desc.target === 0 || desc.target === 3;
  const w = mip(desc.width, level);
  const h = oneD ? 1 : mip(desc.height, level);
  const slices = desc.target === 2 ? mip(desc.depth || 1, level) : 1;
  const lh = sh.dpl >= 2 ? blk(h, fmt.bh) : 1;
  const ld = sh.dpl >= 3 ? mip(sh.z, level) : 1;
  return { w, h, slices, rowBytes: blk(w, fmt.bw) * fmt.bpb, rows: blk(h, fmt.bh),
           th: adjTile(layout.tileH, 8, lh), td: adjTile(layout.tileD, 1, ld),
           base: layout.levelOffsets[level] };
}

/* Offset of (x byte, y row) inside a GOB: public block-linear formula. */
function gobOff(x, y) {
  return ((x % 64 / 32) | 0) * 256 + ((y % 8 / 2) | 0) * 64 +
         ((x % 32 / 16) | 0) * 32 + (y % 2) * 16 + x % 16;
}

function blOffset(x, y, z, rowBytes, rows, th, td) {
  const bh = 1 << th, bd = 1 << td;
  const gobsX = Math.ceil(rowBytes / 64);
  const blocksY = Math.ceil(rows / (8 * bh));
  const block = 512 * bh * bd;
  return Math.floor(z / bd) * gobsX * blocksY * block +
         Math.floor(y / (8 * bh)) * gobsX * block +
         Math.floor(x / 64) * block +
         ((z % bd) * bh + Math.floor((y % (8 * bh)) / 8)) * 512 +
         gobOff(x, y);
}

/* Deswizzle one level of one layer into linear rows. Returns false when the
   source range is outside `heap`. */
export function deswizzleLevel(desc, layout, level, layer, heap, hostBase, dst, pitch) {
  const g = levelGeom(desc, layout, level);
  if (!g || pitch < g.rowBytes) return false;
  if (isLinear(desc)) {
    /* Pitch storage: rows are already in raster order. The reference only
       supports level 0 of a single layer for linear textures. */
    if (level || layer || (desc.target !== 0 && desc.target !== 1 && desc.target !== 7))
      return false;
    const stride = linearStride(desc, fmtInfo(desc.format));
    const rows = desc.target === 0 ? 1 : g.rows;
    if (hostBase < 0 || hostBase + stride * rows > heap.length) return false;
    for (let y = 0; y < rows; y++)
      dst.set(heap.subarray(hostBase + y * stride, hostBase + y * stride + g.rowBytes), y * pitch);
    return true;
  }
  const base = hostBase + layer * layout.layerSize + g.base;
  const end = hostBase + (layer + 1) * layout.layerSize;
  if (base < 0 || base >= end || end > heap.length) return false;
  const src = heap.subarray(base, end);
  for (let z = 0; z < g.slices; z++) {
    for (let y = 0; y < g.rows; y++) {
      const row = (z * g.rows + y) * pitch;
      for (let x = 0; x < g.rowBytes; x += 16) {
        const n = Math.min(16, g.rowBytes - x);
        const off = blOffset(x, y, z, g.rowBytes, g.rows, g.th, g.td);
        if (off + n > src.length) return false;
        dst.set(src.subarray(off, off + n), row + x);
      }
    }
  }
  return true;
}

/* ---------- format conversion ---------- */

/* Convert one linear source row to the WebGPU binding's row layout. `w` is the
   row width in texels (blocks for compressed formats). */
/* float32 -> IEEE half bits (round to nearest, no denormal rounding tricks). */
function f16bits(v) {
  if (v <= 0) return 0;
  if (v >= 1) return 0x3c00;
  const s = v < 0 ? 0x8000 : 0;
  v = Math.abs(v);
  let e = Math.floor(Math.log2(v));
  let m = v / Math.pow(2, e) - 1;
  let exp = e + 15;
  if (exp <= 0) return s;
  let man = Math.round(m * 1024);
  if (man === 1024) { man = 0; exp++; }
  if (exp >= 31) return s | 0x7bff;
  return s | (exp << 10) | man;
}

export function convertRow(kind, src, srcOff, w, dst, dstOff, littleEndian) {
  const dv = new DataView(src.buffer, src.byteOffset, src.byteLength);
  switch (kind) {
    case 'rgba8':
      dst.set(src.subarray(srcOff, srcOff + w * 4), dstOff);
      return w * 4;
    case 'rgbx8':
      for (let i = 0; i < w; i++) {
        dst[dstOff + i * 4] = src[srcOff + i * 4];
        dst[dstOff + i * 4 + 1] = src[srcOff + i * 4 + 1];
        dst[dstOff + i * 4 + 2] = src[srcOff + i * 4 + 2];
        dst[dstOff + i * 4 + 3] = 255;
      }
      return w * 4;
    case 'rgb8':
      for (let i = 0; i < w; i++) {
        dst[dstOff + i * 4] = src[srcOff + i * 3];
        dst[dstOff + i * 4 + 1] = src[srcOff + i * 3 + 1];
        dst[dstOff + i * 4 + 2] = src[srcOff + i * 3 + 2];
        dst[dstOff + i * 4 + 3] = 255;
      }
      return w * 4;
    case 'rgb565':
      for (let i = 0; i < w; i++) {
        const v = dv.getUint16(srcOff + i * 2, littleEndian);
        dst[dstOff + i * 4] = Math.round(((v >> 11) & 31) * 255 / 31);
        dst[dstOff + i * 4 + 1] = Math.round(((v >> 5) & 63) * 255 / 63);
        dst[dstOff + i * 4 + 2] = Math.round((v & 31) * 255 / 31);
        dst[dstOff + i * 4 + 3] = 255;
      }
      return w * 4;
    case 'rgba4':
      for (let i = 0; i < w; i++) {
        const v = dv.getUint16(srcOff + i * 2, littleEndian);
        dst[dstOff + i * 4] = ((v >> 12) & 15) * 17;
        dst[dstOff + i * 4 + 1] = ((v >> 8) & 15) * 17;
        dst[dstOff + i * 4 + 2] = ((v >> 4) & 15) * 17;
        dst[dstOff + i * 4 + 3] = (v & 15) * 17;
      }
      return w * 4;
    case 'rgb5a1':
      for (let i = 0; i < w; i++) {
        const v = dv.getUint16(srcOff + i * 2, littleEndian);
        dst[dstOff + i * 4] = Math.round(((v >> 11) & 31) * 255 / 31);
        dst[dstOff + i * 4 + 1] = Math.round(((v >> 6) & 31) * 255 / 31);
        dst[dstOff + i * 4 + 2] = Math.round(((v >> 1) & 31) * 255 / 31);
        dst[dstOff + i * 4 + 3] = (v & 1) ? 255 : 0;
      }
      return w * 4;
    case 'rgb10a2':
      for (let i = 0; i < w; i++) {
        const v = dv.getUint32(srcOff + i * 4, littleEndian);
        dst[dstOff + i * 4] = Math.round((v & 1023) * 255 / 1023);
        dst[dstOff + i * 4 + 1] = Math.round(((v >> 10) & 1023) * 255 / 1023);
        dst[dstOff + i * 4 + 2] = Math.round(((v >> 20) & 1023) * 255 / 1023);
        dst[dstOff + i * 4 + 3] = ((v >>> 30) & 3) * 85;
      }
      return w * 4;
    case 'rgba16f':
      dst.set(src.subarray(srcOff, srcOff + w * 8), dstOff);
      return w * 8;
    case 'r16': {
      const out = new DataView(dst.buffer, dst.byteOffset, dst.byteLength);
      for (let i = 0; i < w; i++) {
        const v = dv.getUint16(srcOff + i * 2, littleEndian) / 65535;
        out.setUint16(dstOff + i * 2, f16bits(v), littleEndian);
      }
      return w * 2;
    }
    case 'f32r16': {
      const out = new DataView(dst.buffer, dst.byteOffset, dst.byteLength);
      for (let i = 0; i < w; i++) {
        const v = dv.getFloat32(srcOff + i * 4, littleEndian);
        out.setUint16(dstOff + i * 2, f16bits(v), littleEndian);
      }
      return w * 2;
    }
    default:
      return 0;
  }
}

function viewDimension(desc) {
  switch (desc.target) {
    case 0: return { dimension: '2d', view: '2d' }; // Maxwell 1D lookup sampled by 2D instructions
    case 2: return { dimension: '3d', view: '3d' };
    // NVN stores a 1D array's layer count in height. WebGPU represents
    // these rows with a height-one 2D array (as in the native backend).
    case 3: return { dimension: '2d', view: '2d-array' };
    case 4: case 6: return { dimension: '2d', view: '2d-array' };
    case 8: return { dimension: '2d', view: 'cube' };
    case 9: return { dimension: '2d', view: 'cube-array' };
    case 1: case 7: return { dimension: '2d', view: '2d' };
    default: return null;                         /* MSAA, buffer */
  }
}

/* Creation shape shared by CPU texture writes and decoded uploads. */
export function textureExtent(desc) {
  const vd = viewDimension(desc);
  if (!vd) return null;
  const sh = shape(desc);
  return { size: [sh.w, sh.h, sh.dpl === 3 || sh.layered ? sh.z : 1],
           dimension: vd.dimension, viewDimension: vd.view };
}

export function swizzleString(sw) {
  const map = ['0', '1', 'r', 'g', 'b', 'a'];
  if (!sw) return null;
  const s = sw.map((x) => map[x] || 'r').join('');
  return s === 'rgba' ? null : s;
}

/* Decode a guest texture into upload-ready subresources:
   { format, width, height, depthOrArrayLayers, mipLevelCount, view, swizzle,
     levels: [{ width, height, depth, rowBytes, planes: [Uint8Array] }] }
   `planes` are ordered by array layer, or by texel depth for 3D textures. */
export function decodeTexture(desc, layout, heap, hostBase) {
  const fb = formatBinding(desc.format);
  const vd = viewDimension(desc);
  if (!fb || !vd || !layout.bpb || !layout.layers) return null;
  if (desc.samples > 1) return null;                 /* MSAA textures are not sampled through this path */
  if (hostBase < 0 || hostBase + layout.size > heap.length) return null;
  const levels = layout.levels;
  const is3d = desc.target === 2;
  const width = desc.width, height = desc.target === 0 || desc.target === 3 ? 1 : desc.height;
  const depthOrArrayLayers = is3d ? (desc.depth || 1) : layout.layers;
  if (!width || !height) return null;
  if (width > 8192 || height > 8192) return null;
  if (depthOrArrayLayers > 2048) return null;
  const fmt = fmtInfo(desc.format);
  const bytesPerTexel = fmt.bpb;                     /* uncompressed: 1,2,4,8,12,16 */

  const outLevels = [];
  for (let level = 0; level < levels; level++) {
    const g = levelGeom(desc, layout, level);
    if (!g || !g.rowBytes) return null;
    /* Compressed textures need 256-aligned rows for writeTexture. */
    const pitch = fb.block ? Math.ceil(g.rowBytes / 256) * 256 : g.rowBytes;
    const texels = g.rowBytes / bytesPerTexel;
    const outRow = (fb.kind === 'raw' || fb.kind === 'copy' || fb.kind === 'rgba16f') ? pitch
                 : (fb.kind === 'r16' || fb.kind === 'f32r16') ? texels * 2
                 : texels * 4;
    const planes = [];
    /* A 3D level is one contiguous plane of `slices` slices; array layers are
       independent planes uploaded at their own array index. */
    const planeCount = is3d ? 1 : layout.layers;
    const rowsPerPlane = is3d ? g.rows * g.slices : g.rows;
    for (let layer = 0; layer < planeCount; layer++) {
      const linear = new Uint8Array(pitch * rowsPerPlane);
      if (!deswizzleLevel(desc, layout, level, is3d ? 0 : layer, heap, hostBase, linear, pitch))
        return null;
      if (fb.kind === 'raw' || fb.kind === 'copy') { planes.push(linear); continue; }
      const conv = new Uint8Array(outRow * rowsPerPlane);
      for (let y = 0; y < rowsPerPlane; y++) {
        const n = convertRow(fb.kind, linear, y * pitch, texels, conv, y * outRow, true);
        if (!n) return null;
      }
      planes.push(conv);
    }
    outLevels.push({ width: g.w, height: g.h, depth: g.slices,
                     rows: g.rows, rowBytes: outRow,
                     bytesPerRow: outRow, planes });
  }
  return {
    format: fb.wgsl,
    width, height, depthOrArrayLayers, mipLevelCount: levels,
    dimension: vd.dimension, viewDimension: vd.view,
    swizzle: swizzleString(desc.swizzle),
    levels: outLevels,
  };
}

/* Upload a decoded texture. Returns the GPUTexture. */
export function uploadTexture(device, decoded, existing) {
  // Compressed textures and RGB9E5 are sampled/copy resources, never color
  // attachments. Adding RENDER_ATTACHMENT makes their GPUTexture invalid.
  const renderable = !decoded.format.startsWith('bc') && decoded.format !== 'rgb9e5ufloat';
  const compressed = decoded.format.startsWith('bc');
  /* Compressed formats allocate in 4x4 blocks: WebGPU rejects extents that are
     not a multiple of the block size, while NVN pads the storage.  Round the
     allocation up; sampling coordinates are normalized, so the view is
     equivalent for the original size. */
  const allocW = compressed ? Math.ceil(decoded.width / 4) * 4 : decoded.width;
  const allocH = compressed ? Math.ceil(decoded.height / 4) * 4 : decoded.height;
  const tex = existing || device.createTexture({
    size: [allocW, allocH, decoded.depthOrArrayLayers],
    dimension: decoded.dimension,
    format: decoded.format,
    mipLevelCount: decoded.mipLevelCount,
    /* Attachment and copy-src too: a texture sampled in one frame is often a
       render target in another, and both paths must share one GPUTexture. */
    usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST |
           (renderable ? GPUTextureUsage.RENDER_ATTACHMENT : 0) | GPUTextureUsage.COPY_SRC,
  });
  const is3d = decoded.dimension === '3d';
  for (let level = 0; level < decoded.levels.length; level++) {
    const L = decoded.levels[level];
    for (let i = 0; i < L.planes.length; i++) {
      device.queue.writeTexture(
        { texture: tex, mipLevel: level, origin: [0, 0, is3d ? 0 : i] },
        L.planes[i],
        { bytesPerRow: L.bytesPerRow, rowsPerImage: L.rows || L.height },
        { width: compressed ? Math.ceil(L.width / 4) * 4 : L.width,
          height: compressed ? Math.ceil(L.height / 4) * 4 : L.height,
          depthOrArrayLayers: L.depth });
    }
  }
  return tex;
}
