import { test, expect } from '@playwright/test';

test('depth-only and sparse color outputs preserve unwritten attachments', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { createPipeline, parseFragmentOutputs, parseVertexLayout } = await import('/runtime/web/gpu-shader.js');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await adapter.requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const vs = `@vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
      return vec4(p[i], 0.25, 1.); }`;
    const depthOnly = '@fragment fn main() {}';
    const sparse = `struct Out { @location(1) color: vec4<f32> }
      @fragment fn main(@builtin(position) pos: vec4<f32>) -> Out {
        return Out(vec4(0.,1.,0.,1.)); }`;
    const render = async (ps, count) => {
      const pipe = await createPipeline(device, { code: vs }, { code: ps }, {
        format: 'rgba8unorm', vertexBuffers: [], colorCount: count,
        depth: { format: 'depth32float', write: true, compare: 'less' },
      });
      const colors = Array.from({ length: count }, () => device.createTexture({
        size: [4,4], format: 'rgba8unorm',
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC }));
      const depth = device.createTexture({ size: [4,4], format: 'depth32float',
        usage: GPUTextureUsage.RENDER_ATTACHMENT });
      const readback = device.createBuffer({ size: 1024 * count,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      const encoder = device.createCommandEncoder();
      const pass = encoder.beginRenderPass({ colorAttachments: colors.map((tex) => ({
        view: tex.createView(), clearValue: { r: 0, g: 0, b: 1, a: 1 },
        loadOp: 'clear', storeOp: 'store' })), depthStencilAttachment: {
        view: depth.createView(), depthClearValue: 1, depthLoadOp: 'clear', depthStoreOp: 'store' } });
      pass.setPipeline(pipe.pipeline); pass.draw(3); pass.end();
      colors.forEach((tex, i) => encoder.copyTextureToBuffer({ texture: tex },
        { buffer: readback, offset: i * 1024, bytesPerRow: 256 }, [4,4]));
      device.queue.submit([encoder.finish()]);
      await readback.mapAsync(GPUMapMode.READ);
      const mapped = readback.getMappedRange();
      const pixels = colors.map((_, i) => [...new Uint8Array(mapped, i * 1024, 4)]);
      readback.unmap(); readback.destroy(); depth.destroy(); colors.forEach((t) => t.destroy());
      return pixels;
    };
    const depthPixels = await render(depthOnly, 1);
    const sparsePixels = await render(sparse, 2);
    let rejected = false;
    try {
      await createPipeline(device, { code: vs }, { code:
        '@fragment fn main() -> @location(0) vec4<u32> { return vec4<u32>(1u); }' },
        { format: 'rgba8unorm', vertexBuffers: [] });
    } catch { rejected = true; }
    const locations = [...parseFragmentOutputs(sparse)];
    const fragDepth = [...parseFragmentOutputs(
      '@fragment fn main() -> @builtin(frag_depth) f32 { return 0.5; }')];
    const attributes = parseVertexLayout(`@vertex fn main(@builtin(vertex_index) i: u32,
      @location(0) pos: vec2<f32>, @location(3) color: vec4<f32>) -> @builtin(position) vec4<f32> {
      return vec4(pos, 0., 1.); }`).attributes;
    device.destroy();
    return { errors, depthPixels, sparsePixels, rejected, locations, fragDepth, attributes };
  });
  expect(r.errors).toEqual([]);
  expect(r.depthPixels).toEqual([[0, 0, 255, 255]]);
  expect(r.sparsePixels).toEqual([[0, 0, 255, 255], [0, 255, 0, 255]]);
  expect(r.locations).toEqual([1]);
  expect(r.fragDepth).toEqual([]);
  expect(r.rejected).toBe(true);
  expect(r.attributes).toEqual([
    { shaderLocation: 0, offset: 0, format: 'float32x2' },
    { shaderLocation: 3, offset: 8, format: 'float32x4' },
  ]);
});
