import { test, expect } from '@playwright/test';
import { readDrawDepth } from '../../runtime/web/nvn-draw.js';

// Preserve the distinction between missing state and disabled state.
// A truncated v3 packet cannot read any bytes from the next ring slot.
test('depth extension distinguishes old packets, disabled tests and zero clears', () => {
  // A nonzero prefix catches accidental offsets relative to the heap.
  // End the buffer exactly at the new packet boundary to detect overreads.
  const base = 16;
  const dv = new DataView(new ArrayBuffer(base + 3192));
  const decode = size => {
    const packet = {};
    readDrawDepth(dv, base, size, packet);
    return packet;
  };
  // Guard the full eight-byte extension even for state-only packets.
  dv.setUint32(base + 3184, 0x100, true);
  expect(decode(3184)).toEqual({});
  expect(decode(3191)).toEqual({});
  expect(decode(3192)).toEqual({ depthState: 0 });
  // Reuse the same storage as a ring writer would. The tag changes
  // the record kind even when the entire float payload remains zero.
  // Clear values use a separate float word. Zero is common for greater.
  dv.setUint32(base + 3184, 0x200, true);
  expect(decode(3192)).toEqual({ depthClear: 0 });
  dv.setFloat32(base + 3188, 0.25, true);
  expect(decode(3192)).toEqual({ depthClear: 0.25 });
});

// Run every case with the same shader pair, topology and targets. Reusing
// the first pipeline for different compare/write modes changes the pixels.
test('recorded depth tests, writes and in-frame clears control actual fragments', async ({ page }) => {
  await page.goto('/health');
  const result = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    const gpu = { device, format: 'rgba8unorm' };
    const mod = { HEAPU8: new Uint8Array(65536), _nx_nvn_present_storage_lo: () => 0 };
    // All triangles sit at 0.25. Writing to D16 rounds this value up,
    // so a second identical fragment cannot pass a strict greater test.
    const vs = `@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.25,1.);}`;
    const ps = '@fragment fn main()->@location(0)vec4<f32>{return vec4(1.,0.,0.,1.);}';
    const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => mod, getManifest: () => ({ shaders: {} }),
      pipelines: new Map([[1, {vs:'v', ps:'p'}], [2, {vs:'v', ps:'empty'}]]),
      compiled: new Map([['v',{code:vs}], ['p',{code:ps}], ['empty',{code:'@fragment fn main(){}'}]]) });
    // A one-pixel scissor selects a column. Only that column can change
    // color, even when a subsequent clear resets the entire depth image.
    replay.textureDesc = (_, serial) => ({ guest: serial * 4096, width: 7, height: 1,
      format: serial === 1 ? 0x25 : 0x32, target: 1, levels: 1, depth: 1, samples: 1, view: {} });
    const draw = (x, depthState, prog = 1) => ({ prog, prim: 4, count: 3, depthState, sc: [x,0,1,1],
      va: [], vs: [], vb: [], ub: [], vp: [], tex: [], rtsnap: [1], depthsnap: 2 });
    // These commands deliberately have no program, count or color.
    // A draw-only queue filter would silently discard both clears.
    const clear = depthClear => ({ depthClear, depthsnap: 2, rtsnap: [], prog: 0, count: 0 });
    // Compare functions use the NVN numeric values. State 2 disables
    // testing with the write bit still set. A disabled test cannot write.
    // The first three columns distinguish legacy less, never, and greater.
    // Program 2 changes no color. Any accidental depth write in columns
    // 4 or 5 blocks the subsequent greater test from producing red.
    // Column 6 requires a second explicit clear back to one.
    for (const packet of [draw(0), draw(1, 7), draw(2, 23), clear(0), draw(3, 23),
                          draw(4, 2, 2), draw(4, 23), draw(5, 21, 2), draw(5, 23),
                          clear(1), draw(6, 11)]) replay.enqueue(packet);
    await replay.render(replay.pending.splice(0), [0,0,1,1]);
    // A single color readback covers all seven columns. Clearing depth
    // must preserve the earlier color results in the very same frame.
    const buffer = device.createBuffer({ size: 256, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({ texture: replay.targetTexture(device, 1).tex }, { buffer, bytesPerRow: 256 }, [7,1]);
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const bytes = new Uint8Array(buffer.getMappedRange());
    const red = Array.from({length: 7}, (_, x) => bytes[4*x]);
    buffer.unmap(); buffer.destroy(); device.destroy();
    return { red, errors, reasons: replay.reasons, draws: replay.draws, clears: replay.depthClears };
  });
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.red).toEqual([255,0,0,255,255,255,255]);
  // Missing or extra commands can be invisible in the final pixels.
  // Verify that clear-only records do not inflate the geometry counter.
  expect(result.draws).toBe(9);
  expect(result.clears).toBe(2);
});
