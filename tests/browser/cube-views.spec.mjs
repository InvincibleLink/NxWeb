import { test, expect } from '@playwright/test';

test('cube render targets and sampling share the same layered storage', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { requestGameDevice } = await import('/runtime/web/gpu-device.js');
    const { createPipeline } = await import('/runtime/web/gpu-shader.js');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await requestGameDevice(adapter);
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const results = [];
    for (const array of [false, true]) {
      const desc = { guest: 8192, target: array ? 9 : 8, width: 4, height: 4,
        depth: array ? 12 : 1, levels: 1, samples: 1, format: 0x25,
        view: { baseLevel: 0, minLayer: array ? 9 : 3 } };
      const replay = new NvnReplayer({ getGpu: () => ({ device }) });
      replay.textureDesc = (_handle, serial) => serial === 2
        ? { ...desc, view: { baseLevel: 0, minLayer: 0, layers: array ? 12 : 6 } } : desc;
      const entry = replay.targetTexture(device, 1);
      const sampled = replay.textureFor(device, 1, 2);
      const encoder = device.createCommandEncoder();
      encoder.beginRenderPass({ colorAttachments: [{ view: replay.attachmentView(entry, 1),
        loadOp: 'clear', storeOp: 'store', clearValue: { r: 0.25, g: 0.5, b: 1, a: 1 } }] }).end();
      const vs = `@vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
        let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.)); return vec4(p[i],0.,1.); }`;
      const ps = `@group(0) @binding(0) var image: texture_cube${array ? '_array' : ''}<f32>;
        @group(0) @binding(1) var smp: sampler;
        @fragment fn main() -> @location(0) vec4<f32> {
          return textureSampleLevel(image,smp,vec3<f32>(0.,-1.,0.),${array ? '1i,' : ''}0f); }`;
      const pipe = await createPipeline(device, { code: vs }, { code: ps },
        { format: 'rgba8unorm', vertexBuffers: [] });
      const bind = device.createBindGroup({ layout: pipe.bgl, entries: [
        { binding: pipe.shift, resource: sampled.view },
        { binding: pipe.shift + 1, resource: device.createSampler() }] });
      const target = device.createTexture({ size: [4,4], format: 'rgba8unorm',
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
      const buffer = device.createBuffer({ size: 1024,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(),
        loadOp: 'clear', storeOp: 'store' }] });
      pass.setPipeline(pipe.pipeline); pass.setBindGroup(0, bind); pass.draw(3); pass.end();
      encoder.copyTextureToBuffer({ texture: target }, { buffer, bytesPerRow: 256 }, [4,4]);
      device.queue.submit([encoder.finish()]);
      await buffer.mapAsync(GPUMapMode.READ);
      results.push({ layers: entry.tex.depthOrArrayLayers, shared: sampled.tex === entry.tex,
        pixel: [...new Uint8Array(buffer.getMappedRange(), 0, 4)] });
      buffer.unmap(); buffer.destroy(); target.destroy(); entry.tex.destroy();
    }
    device.destroy();
    return { errors, results };
  });
  expect(r.errors).toEqual([]);
  expect(r.results).toEqual([
    { layers: 6, shared: true, pixel: [64, 128, 255, 255] },
    { layers: 12, shared: true, pixel: [64, 128, 255, 255] },
  ]);
});
