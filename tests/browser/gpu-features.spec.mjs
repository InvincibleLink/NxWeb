import { test, expect } from '@playwright/test';

test('game device enables packed HDR rendering and component swizzle', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { requestGameDevice } = await import('/runtime/web/gpu-device.js');
    const { createPipeline } = await import('/runtime/web/gpu-shader.js');
    const { uploadTexture } = await import('/runtime/web/nvn-texture.js');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await requestGameDevice(adapter);
    const features = [...device.features];
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const hdr = device.createTexture({ size: [4,4], format: 'rg11b10ufloat',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING });
    const target = device.createTexture({ size: [4,4], format: 'rgba8unorm',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
    const vs = `@vertex fn main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.)); return vec4(p[i],0.,1.); }`;
    const ps = `@group(0) @binding(0) var hdr: texture_2d<f32>;
      @fragment fn main() -> @location(0) vec4<f32> { return textureLoad(hdr,vec2<i32>(0),0); }`;
    const pipe = await createPipeline(device, { code: vs }, { code: ps },
                                      { format: 'rgba8unorm', vertexBuffers: [] });
    const fields = Array.from({ length: 6 }, (_, i) => `@location(${i}) c${i}: vec4<f32>`).join(',');
    const mrt = await createPipeline(device, { code: vs }, { code:
      `struct MRT { ${fields} } @fragment fn main() -> MRT {
        return MRT(${Array(6).fill('vec4(1.,0.,0.,1.)').join(',')}); }` },
      { format: 'rg11b10ufloat', vertexBuffers: [], colorCount: 6 });
    const bind = device.createBindGroup({ layout: pipe.bgl, entries: [
      { binding: pipe.shift, resource: hdr.createView({ swizzle: 'bgra' }) } ] });
    const readback = device.createBuffer({ size: 1024,
      usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    const block = new Uint8Array(256); block.set([255, 255]);
    const bc = uploadTexture(device, { format: 'bc4-r-unorm', width: 4, height: 4,
      depthOrArrayLayers: 1, dimension: '2d', mipLevelCount: 3,
      levels: [4, 2, 1].map((n) => ({ width: n, height: n, depth: 1,
        bytesPerRow: 256, rows: 1, planes: [block] })) });
    encoder.beginRenderPass({ colorAttachments: [{ view: hdr.createView(),
      clearValue: { r: 1, g: 0.5, b: 0.25, a: 1 }, loadOp: 'clear', storeOp: 'store' }] }).end();
    const pass = encoder.beginRenderPass({ colorAttachments: [{ view: target.createView(),
      loadOp: 'clear', storeOp: 'store' }] });
    pass.setPipeline(pipe.pipeline); pass.setBindGroup(0, bind); pass.draw(3); pass.end();
    encoder.copyTextureToBuffer({ texture: target }, { buffer: readback, bytesPerRow: 256 }, [4,4]);
    device.queue.submit([encoder.finish()]);
    await readback.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(readback.getMappedRange(), 0, 4)];
    const bcRenderable = !!(bc.usage & GPUTextureUsage.RENDER_ATTACHMENT);
    readback.unmap(); readback.destroy(); hdr.destroy(); target.destroy(); bc.destroy(); device.destroy();
    return { features, errors, pixel, bcRenderable, mrt: !!mrt.pipeline };
  });
  expect(r.features).toContain('rg11b10ufloat-renderable');
  expect(r.features.some((f) => f.endsWith('texture-component-swizzle'))).toBe(true);
  expect(r.errors).toEqual([]);
  expect(r.pixel).toEqual([64, 128, 255, 255]);
  expect(r.bcRenderable).toBe(false);
  expect(r.mrt).toBe(true);
});
