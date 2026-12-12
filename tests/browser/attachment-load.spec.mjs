import { test, expect } from '@playwright/test';

// A guest can bind another descriptor for the same renderable subresource.
// Switching descriptors alone must never erase the preceding draw's pixels.
test('attachment aliases load prior color while distinct layers and mips clear independently', async ({ page }) => {
  await page.goto('/health');
  const result = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    const gpu = { device, format: 'rgba8unorm' };
    // Do not present any image. Read each subresource from its actual GPU
    // storage after the passes have completed in a single command buffer.
    const mod = { HEAPU8: new Uint8Array(65536), _nx_nvn_present_storage_lo: () => 0 };
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32) -> @builtin(position) vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
      return vec4(p[i],0.25,1.);}`;
    // Only program 1 writes color. Program 2 leaves the target untouched,
    // so any changed pixel is a load/store issue, independent of blending.
    const red = '@fragment fn main()->@location(0)vec4<f32>{return vec4(1.,0.,0.,1.);}';
    const empty = '@fragment fn main(){}';
    const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => mod, getManifest: () => ({ shaders: {} }),
      pipelines: new Map([[1, {vs:'v', ps:'red'}], [2, {vs:'v', ps:'empty'}]]),
      compiled: new Map([['v',{code:vs}], ['red',{code:red}], ['empty',{code:empty}]]) });
    // Serials 1 and 4 select identical layer/mip pairs. Serials 2 and 3
    // share the allocation but target independent subresources. Blue is the
    // clear value, so we can distinguish initialization from all-zero memory.
    const views = [[0,0], [0,1], [1,0], [0,0]];
    replay.textureDesc = (_, serial) => ({
      guest: 4096, width: 2, height: 2, format: 0x25, target: 4, levels: 2, depth: 2, samples: 1,
      view: { baseLevel: views[serial-1][0], minLayer: views[serial-1][1], levels: 1, layers: 1 },
    });
    // Keep all packets in the same guest frame. Frame changes must
    // still reset the first-use set, unlike a simple view change.
    const packets = views.map((_, i) => ({ prog: i ? 2 : 1, prim: 4, count: 3,
      va: [], vs: [], vb: [], ub: [], vp: [], sc: [], tex: [], rtsnap: [i+1], depthsnap: 0 }));
    await replay.render(packets, [0,0,1,1]);
    const texture = replay.targetTexture(device, 1).tex;
    const buffer = device.createBuffer({ size: 768, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    // The alias and original use the same texel. Read just three locations,
    // each in its own aligned row, to cover both dimensions of identity.
    for (const [i, [mipLevel, layer]] of views.slice(0,3).entries()) {
      encoder.copyTextureToBuffer({ texture, mipLevel, origin:[0,0,layer] },
        { buffer, offset: 256*i, bytesPerRow: 256 }, [1,1,1]);
    }
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    // One mapping covers the buffer. Copy out the bytes before unmapping
    // so the browser can safely release GPU allocations on test teardown.
    const mapped = buffer.getMappedRange();
    const pixels = [0,1,2].map(i => [...new Uint8Array(mapped, 256*i, 4)]);
    buffer.unmap(); buffer.destroy(); texture.destroy(); device.destroy();
    return { pixels, errors, reasons: replay.reasons, draws: replay.draws };
  });
  // Require actual pass execution. Missing the final draw could otherwise
  // also leave a correct-looking red pixel in the original layer.
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.draws).toBe(4);
  expect(result.pixels).toEqual([[255,0,0,255], [0,0,255,255], [0,0,255,255]]);
});
