import { test, expect } from '@playwright/test';
import { readDrawUniforms } from '../../runtime/web/nvn-draw.js';

// Place a packet after an unrelated prefix. A DataView ending exactly at
// the declared boundary catches attempts to read an incomplete extension.
function bindings(size) {
  // A nonzero base rules out accidentally indexing the start of the heap.
  const base = 32;
  const dv = new DataView(new ArrayBuffer(base + size));
  // The last original pair lives in two separate stage-major tables.
  // A high address word checks that neither path truncates a GPU address.
  dv.setBigUint64(base + 704, 0x100001000n, true);
  dv.setBigUint64(base + 896, 256n, true);
  if (size >= 3184) {
    // First extension binding, a sparse fragment binding, and the final
    // compute binding exercise both stage stride and the last valid byte.
    for (const offset of [2224, 2384, 3168]) {
      dv.setBigUint64(base + offset, BigInt(offset), true);
      dv.setBigUint64(base + offset + 8, 64n, true);
    }
  }
  return readDrawUniforms(base, size, off => Number(dv.getBigUint64(off, true)));
}

test('extended uniforms preserve sparse user slots and the original draw ABI', () => {
  const legacy = { stage: 5, idx: 3, addr: 0x100001000, size: 256 };
  // A partial tail must not borrow bytes from the next packet.
  // The old prefix remains readable independently of the extension.
  expect(bindings(2224)).toEqual([legacy]);
  expect(bindings(3183)).toEqual([legacy]);
  // Stage-major order keeps the original stage 5 entry before the
  // appended compute range. Slot numbers remain local to each stage.
  // Lengths distinguish the old split arrays from interleaved pairs.
  expect(bindings(3184)).toEqual([
    { stage: 0, idx: 4, addr: 2224, size: 64 },
    { stage: 1, idx: 4, addr: 2384, size: 64 },
    legacy,
    { stage: 5, idx: 13, addr: 3168, size: 64 },
  ]);
});
