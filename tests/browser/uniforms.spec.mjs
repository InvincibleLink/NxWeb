import { test, expect } from '@playwright/test';

// A synthetic draw verifies the bytes reaching both shader stages. Binding
// numbers, sparse Maxwell slots and NVN indices deliberately differ.
test('NVN reflected uniform slots reach vertex and fragment shaders', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await adapter.requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const vs = `
      struct U { data: array<vec4<f32>,4096> }
      @group(0) @binding(5) var<uniform> transform: U;
      @vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
        let points = array<vec2<f32>, 3>(vec2(-1., -1.), vec2(3., -1.), vec2(-1., 3.));
        return vec4(points[i] * transform.data[0].xy, transform.data[4095].x, 1.);
      }`;
    const ps = `
      struct U { data: array<vec4<f32>,4096> }
      @group(0) @binding(1) var<uniform> tint: U;
      @fragment fn main() -> @location(0) vec4<f32> { return tint.data[0]; }`;
    const heap = new Uint8Array(256);
    new Float32Array(heap.buffer, 64, 4).set([1, 1, 0, 0]);
    new Float32Array(heap.buffer, 192, 4).set([0.2, 0.6, 1, 1]);
    const manifest = { shaders: {
      vertex: { resources: [{ binding: 5, old_binding: 9, cbuf_slot: 5 }] },
      fragment: { resources: [{ binding: 1, old_binding: 4, cbuf_slot: 3 }] },
    }};
    const replay = new NvnReplayer({
      getManifest: () => manifest, getGpu: () => ({ device, format: 'rgba8unorm' }),
      pipelines: new Map([[99, { vs: 'vertex', ps: 'fragment' }]]),
      compiled: new Map([['vertex', { code: vs }], ['fragment', { code: ps }]]),
      getModule: () => ({ HEAPU8: heap, _nx_nvn_g2p: (lo) => lo, _nx_nvn_mem_addr: () => 0 }),
    });
    const pkt = { prog: 99, prim: 4, va: [], vs: [], ub: [
      { stage: 0, idx: 2, addr: 64, size: 16 },
      { stage: 0, idx: 9, addr: 128, size: 16 }, // old-binding decoy
      { stage: 0, idx: 0, addr: 128, size: 16 }, // wrong-stage decoy
      { stage: 1, idx: 0, addr: 192, size: 16 },
    ]};
    const pipe = await replay.pipelineFor(pkt, { left: 1 });
    const cache = new Map();
    const bg = replay.bindGroup(device, pipe, pkt, cache);
    const target = device.createTexture({ size: [4, 4], format: 'rgba8unorm',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
    const readback = device.createBuffer({ size: 1024,
      usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
    const encoder = device.createCommandEncoder();
    const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(),
      clearValue: { r: 0, g: 0, b: 0, a: 1 }, loadOp: 'clear', storeOp: 'store' }] });
    pass.setPipeline(pipe.pipeline);
    pass.setBindGroup(0, bg);
    pass.draw(3);
    pass.end();
    encoder.copyTextureToBuffer({ texture: target }, { buffer: readback, bytesPerRow: 256 }, [4, 4]);
    device.queue.submit([encoder.finish()]);
    await readback.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(readback.getMappedRange(), 256 + 8, 4)];
    readback.unmap();
    const result = { pixel, errors, uniforms: { ...replay.uniforms },
                     plan: replay.planFor(pipe).map((b) => [b.stage, b.binding, b.cbufSlot]) };
    for (const buffer of cache.values()) buffer.destroy();
    readback.destroy(); target.destroy(); device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);
  expect(r.pixel).toEqual([51, 153, 255, 255]);
  expect(r.uniforms.bound).toBe(2);
  expect(r.uniforms.unbound + r.uniforms.uploadFailed).toBe(0);
  expect(r.plan).toEqual([[0, 5, 5], [1, 7, 3]]);
});

test('c1 static shader constants supply bank 1 without a guest UBO', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const vs = `@vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>, 3>(vec2(-1., -1.), vec2(3., -1.), vec2(-1., 3.));
      return vec4(p[i], 0., 1.); }`;
    const ps = `struct U { data: array<vec4<f32>,4096> }
      @group(0) @binding(1) var<uniform> fp_c1_: U;
      @fragment fn main() -> @location(0) vec4<f32> { return fp_c1_.data[0]; }`;
    // 1.0, 0.5, 0.75, 1.0 in little-endian float32.
    const manifest = { shaders: {
      vertex: { resources: [] },
      fragment: { resources: [{ binding: 1, old_binding: 4, cbuf_slot: 1 }],
                  c1: '0000803f0000003f0000403f0000803f' },
    }};
    const replay = new NvnReplayer({
      getManifest: () => manifest, getGpu: () => ({ device, format: 'rgba8unorm' }),
      pipelines: new Map([[7, { vs: 'vertex', ps: 'fragment' }]]),
      compiled: new Map([['vertex', { code: vs }], ['fragment', { code: ps }]]),
      getModule: () => ({ HEAPU8: new Uint8Array(64) }),
    });
    const uploads = [];
    replay.guestBuffer = (...args) => { uploads.push(args); return null; };
    const pkt = { prog: 7, prim: 4, va: [], vs: [], ub: [] };
    const pipe = await replay.pipelineFor(pkt, { left: 1 });
    const bg = replay.bindGroup(device, pipe, pkt, new Map());
    const target = device.createTexture({ size: [1, 1], format: 'rgba8unorm',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
    const readback = device.createBuffer({ size: 256,
      usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
    const encoder = device.createCommandEncoder();
    const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(),
      clearValue: { r: 0, g: 0, b: 0, a: 1 }, loadOp: 'clear', storeOp: 'store' }] });
    pass.setPipeline(pipe.pipeline);
    pass.setBindGroup(0, bg);
    pass.draw(3);
    pass.end();
    encoder.copyTextureToBuffer({ texture: target }, { buffer: readback, bytesPerRow: 256 }, [1, 1]);
    device.queue.submit([encoder.finish()]);
    await readback.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(readback.getMappedRange(), 0, 4)];
    readback.unmap();
    const result = { pixel, errors, uploads: uploads.length, uniforms: { ...replay.uniforms } };
    readback.destroy(); target.destroy(); device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);
  expect(r.pixel).toEqual([255, 128, 191, 255]);
  expect(r.uploads).toBe(0);
  expect(r.uniforms.c1).toBe(1);
  expect(r.uniforms.reserved).toBe(0);
});

test('reserved and unreflected uniforms do not borrow a guest UBO', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const uploads = [];
    const replay = new NvnReplayer({ getManifest: () => ({ shaders: {
      vs: { resources: [{ binding: 0, old_binding: 0, cbuf_slot: 1 },
                         { binding: 1, old_binding: 0 }] },
    }}), getGpu: () => ({}) });
    replay.guestBuffer = (...args) => { uploads.push(args); return {}; };
    const device = { createBuffer: () => ({ unmap() {} }), createBindGroup: (desc) => desc };
    const pipe = { vs: 'vs', ps: 'ps', shift: 2,
      vsBindings: new Map([[0, { space: 'uniform' }], [1, { space: 'uniform' }]]),
      psBindings: new Map(), pipeline: { getBindGroupLayout: () => ({}) } };
    replay.bindGroup(device, pipe, { ub: [{ stage: 0, idx: 0, addr: 64, size: 16 }] }, new Map());
    return { uniforms: replay.uniforms, uploads: uploads.length };
  });
  expect(r.uploads).toBe(0);
  expect(r.uniforms.reserved).toBe(1);
  expect(r.uniforms.unreflected).toBe(1);
});
