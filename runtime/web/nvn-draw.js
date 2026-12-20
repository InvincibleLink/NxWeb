// Mirror NvnDrawPacket's original prefix and appended snapshot array.
// Older modules stop after the scissor rectangle, before any serials.
export const NVN_DRAW_SIZE = 1784;
const TEXTURE_OFFSET = 904;
const STAGE_SLOTS = 16;
const TEXTURE_COUNT = 6 * STAGE_SLOTS;
export const NVN_SNAPSHOT_END = NVN_DRAW_SIZE + TEXTURE_COUNT * 4;
// Combined slots 16..31 follow the depth payload. The earlier table
// remains at its original offsets even in extended packets.
const HIGH_HANDLES = 3192;
const HIGH_SERIALS = HIGH_HANDLES + TEXTURE_COUNT * 8;
const HIGH_END = HIGH_SERIALS + TEXTURE_COUNT * 4;

// Read every bound slot, preserving holes and per-stage indices. The number
// of color attachments (eight) does not limit the sampled texture table.
// The worker validates the ring sequence again before publishing the result.
export function readDrawTextures(dv, base, size, u64) {
  const textures = [];
  const hasSnapshots = size >= NVN_SNAPSHOT_END;
  for (let slot = 0; slot < TEXTURE_COUNT; slot++) {
    const handle = u64(base + TEXTURE_OFFSET + slot * 8);
    if (!handle) continue;
    // A serial belongs to its physical slot, even after compacting the list.
    // Never read the next ring entry when the legacy packet has no serials.
    const serial = hasSnapshots ? dv.getUint32(base + NVN_DRAW_SIZE + slot * 4, true) : 0;
    textures.push({ stage: Math.floor(slot / STAGE_SLOTS), idx: slot % STAGE_SLOTS, handle, serial });
  }
  // Require the complete extension, including the final snapshot, before
  // touching it. Keep low bindings first for consumers of legacy samples.
  if (size >= HIGH_END) {
    for (let slot = 0; slot < TEXTURE_COUNT; slot++) {
      const handle = u64(base + HIGH_HANDLES + slot * 8);
      if (handle) {
        const serial = dv.getUint32(base + HIGH_SERIALS + slot * 4, true);
        textures.push({ stage: Math.floor(slot / STAGE_SLOTS),
          idx: STAGE_SLOTS + slot % STAGE_SLOTS, handle, serial });
      }
    }
  }
  return textures;
}

// Original packets have separate address and size arrays of 6 x 4 slots.
// The appended extension carries ten address/size pairs per stage. Check
// its entire size before reading a single byte, including on older modules.
const EXTRA_UB_OFFSET = 2224;
const EXTRA_UB_COUNT = 10;
const EXTENDED_SIZE = EXTRA_UB_OFFSET + 6 * EXTRA_UB_COUNT * 16;

export function readDrawUniforms(base, size, u64) {
  // Use the worker's shared u64 reader for both guest addresses and
  // lengths. Keep the same object shape for the inline snapshot stage.
  const bindings = [];
  for (let stage = 0; stage < 6; stage++) {
    // The original four slots keep their byte offsets in both layouts.
    // An address or size of zero is meaningful when the other is nonzero.
    for (let idx = 0; idx < 4; idx++) {
      const off = base + (stage * 4 + idx) * 8;
      const addr = u64(off + 520), length = u64(off + 712);
      if (addr || length) bindings.push({ stage, idx, addr, size: length });
    }
    if (size < EXTENDED_SIZE) continue;
    // Keep holes so manifest cbuf_slot minus three always names the same
    // user binding, including when the first four slots are all empty.
    for (let k = 0; k < EXTRA_UB_COUNT; k++) {
      const off = base + EXTRA_UB_OFFSET + (stage * EXTRA_UB_COUNT + k) * 16;
      const addr = u64(off), length = u64(off + 8);
      if (addr || length) bindings.push({ stage, idx: k + 4, addr, size: length });
    }
  }
  return bindings;
}

// The depth extension follows the complete v2 uniform table. Do not
// inspect padding or borrow bytes from the next slot in an older ring.
// A valid state can be zero and a valid clear can also be zero.
export function readDrawDepth(dv, base, size, packet) {
  if (size < EXTENDED_SIZE + 8) return;
  const flags = dv.getUint32(base + EXTENDED_SIZE, true);
  // A clear has no associated shader, geometry or comparison function.
  // Draws without a guest binding keep the original replay defaults.
  if (flags & 0x200) packet.depthClear = dv.getFloat32(base + EXTENDED_SIZE + 4, true);
  else if (flags & 0x100) packet.depthState = flags & 0x3f;
}


// Compute dispatch extension: stage-5 storage buffers and images follow the
// combined texture snapshot and are only present in extended packets.
export const NVN_COMPUTE_OFFSET = 4344;
export const NVN_COMPUTE_SIZE = 4792;
export function readDrawCompute(dv, base, size, u64) {
  if (size < NVN_COMPUTE_SIZE) return { buffers: [], images: [] };
  const buffers = [], images = [];
  for (let i = 0; i < 16; i++) {
    const addr = u64(base + NVN_COMPUTE_OFFSET + i * 8);
    const len = u64(base + NVN_COMPUTE_OFFSET + 128 + i * 8);
    if (addr || len) buffers.push({ idx: i, addr, size: len });
  }
  for (let i = 0; i < 16; i++) {
    const handle = u64(base + NVN_COMPUTE_OFFSET + 256 + i * 8);
    if (handle) {
      const serial = dv.getUint32(base + NVN_COMPUTE_OFFSET + 384 + i * 4, true);
      images.push({ stage: 5, idx: i, handle, serial });
    }
  }
  return { buffers, images };
}
