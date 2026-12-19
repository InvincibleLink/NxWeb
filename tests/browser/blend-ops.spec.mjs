import { test, expect } from '@playwright/test';

// NVN ignores blend factors for min/max equations, while WebGPU rejects
// any factor other than One. The recorded factors must not fail validation.
test('min/max blend operations ignore recorded factors', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [], logs = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    const gpu = { device, format: 'rgba8unorm' };
    const vs = `@vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
      return vec4(p[i], 0., 1.); }`;
    const ps = `@fragment fn main() -> @location(0) vec4<f32> { return vec4(0.75, 0., 0., 1.); }`;
    const base = `@fragment fn main() -> @location(0) vec4<f32> { return vec4(0., 0.25, 0., 1.); }`;
    // op=5 max, opA=1 add; src/dst factors are non-One (5 and 6).
    // op_rgb=5 (max), op_a=1 (add), factors: rgb src-alpha/inv-src-alpha, alpha one/one.
    const blendState = (5n << 31n) | (1n << 34n) | (5n << 3n) | (6n << 10n) | (2n << 17n) | (2n << 24n);
    const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => ({ HEAPU8: new Uint8Array(1024), _nx_nvn_present_storage_lo: () => 0 }),
      getManifest: () => ({ shaders: {} }),
      compiled: new Map([['v', { code: vs }], ['p', { code: ps }], ['b', { code: base }]]),
      pipelines: new Map([[1, { vs: 'v', ps: 'p' }], [2, { vs: 'v', ps: 'b' }]]), push: s => logs.push(s) });
    replay.textureDesc = () => ({ guest: 0x5000, width: 2, height: 2, depth: 1,
      target: 1, levels: 1, samples: 1, format: 0x25, view: {} });
    const packet = { prog: 1, prim: 4, count: 3, va: [], vs: [], vb: [], ub: [], vp: [],
      sc: [], tex: [], rtsnap: [2], depthsnap: 0 };
    await replay.render([{ ...packet, prog: 2 }, { ...packet, colorState: 1, blendState }], [0, 0, 0, 1]);
    const buffer = device.createBuffer({ size: 256, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({ texture: replay.targetTexture(device, 2).tex },
      { buffer, bytesPerRow: 256 }, [1, 1]);
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(buffer.getMappedRange(), 0, 4)];
    buffer.unmap(); buffer.destroy();
    for (const e of replay.store.values()) e.tex.destroy();
    device.destroy();
    return { errors, logs, pixel, reasons: replay.reasons, draws: replay.draws };
  });
  expect(r.logs.filter(l => /error|fail/i.test(l))).toEqual([]);
  expect(r.errors).toEqual([]);
  expect(r.reasons).toEqual({});
  expect(r.draws).toBe(2);
  // max(src,dst) per channel: (0.75,0,0,1) over (0,0.25,0,1).
  expect(r.pixel).toEqual([191, 64, 0, 255]);
});
