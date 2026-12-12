import { test, expect } from '@playwright/test';

// Attach one slice at a time, then consume the same storage through a
// different descriptor. A color conversion cannot satisfy a depth binding.
// NVN also binds R16_UNORM color outputs as comparison inputs. That path
// needs a depth representation even though the original pass wrote color.
for (const color of [false, true]) test(`reflected depth sampling retains three ${color ? 'R16' : 'D16'} layers`, async ({ page }) => {
  await page.goto('/health');
  const result = await page.evaluate(async color => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    // An explicit but idle window keeps offscreen passes off the canvas.
    // Read the RGBA target directly after the depth sampling draw.
    const gpu = { device, format: 'rgba8unorm' };
    const mod = { HEAPU8: new Uint8Array(65536), _nx_nvn_present_storage_lo: () => 0 };
    // A full-screen triangle gives every layer a known constant value.
    // Using no vertex buffer avoids dependence on guest memory contents.
    const vertex = z => `@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],${z},1.);}`;
    // Assign a different depth per layer. Reverse depth order across the
    // first two slices to expose unintentional use of a single shared slice.
    const compiled = new Map([['empty', {code: '@fragment fn main(){}'}]]);
    const pipelines = new Map();
    for (const [i, z] of [0.5, 0.25, 0.75].entries()) {
      compiled.set('v' + i, { code: vertex(z) });
      // Produce the same normalized value through a color attachment.
      // Different storage formats should be indistinguishable to the reader.
      compiled.set('c' + i, { code: `@fragment fn main()->@location(0)vec4<f32>{return vec4(${z});}` });
      pipelines.set(i + 1, { vs: 'v' + i, ps: color ? 'c' + i : 'empty' });
    }
    // Sample all three layers, including the nonzero base-layer attachments.
    // Any zero-initialized replacement or dummy produces a different pixel.
    compiled.set('sample', { code: `@group(0) @binding(0) var image:texture_depth_2d_array;
      @fragment fn main()->@location(0)vec4<f32>{
        let p=vec2<i32>(0);return vec4(textureLoad(image,p,0,0),
        textureLoad(image,p,1,0),textureLoad(image,p,2,0),1.);}` });
    pipelines.set(4, { vs: 'v0', ps: 'sample' });
    // Manifest slot 9 must be resolved through the real bind-group code.
    // A direct bind to a test-created texture would bypass the original bug.
    const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => mod, compiled, pipelines,
      getManifest: () => ({ shaders: { sample: { resources: [{ binding: 0, texture_slot: 9 }] } } }) });
    // Serials 1..3 are individual attachment views, 4 is the full array.
    // Keep a real backing buffer for the old float-conversion path so the
    // red test fails at bind group validation rather than a missing upload.
    const base = { width: 2, height: 2, levels: 1, samples: 1, flags: 0 };
    replay.textureDesc = (_, serial) => serial === 5
      ? { ...base, guest: 16384, format: 0x25, target: 1, depth: 1, view: {} }
      : { ...base, guest: 4096, host: 4096, format: color ? 0x06 : 0x32, target: 4, depth: 3,
          view: serial === 4 ? {} : { minLayer: serial - 1, layers: 1 } };
    const packet = { prim: 4, count: 3, va: [], vs: [], vb: [], ub: [], vp: [], sc: [], tex: [], rtsnap: [] };
    // Keep producers and consumer in one submit. A CPU round trip between
    // passes could mask an incorrect choice of backing storage.
    const draws = [1, 2, 3].map(i => ({ ...packet, prog: i, depthsnap: color ? 0 : i, rtsnap: color ? [i] : [] }));
    draws.push({ ...packet, prog: 4, rtsnap: [5], tex: [{ stage: 1, idx: 9, handle: 1, serial: 4 }] });
    await replay.render(draws, [0, 0, 0, 1]);
    // Read back only the color result. This also covers devices that do not
    // expose raw depth/stencil copies through a CPU mapping.
    const buffer = device.createBuffer({ size: 256, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({ texture: replay.targetTexture(device, 5).tex }, { buffer, bytesPerRow: 256 }, [1, 1]);
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    // Copy before destroying mapped storage. Both the layer views and the
    // sampled view must refer to a single texture owned by the store.
    const pixel = [...new Uint8Array(buffer.getMappedRange(), 0, 4)];
    buffer.unmap(); buffer.destroy();
    for (const entry of replay.store.values()) entry.tex.destroy();
    device.destroy();
    return { pixel, errors, draws: replay.draws, defaults: replay.textureDefaultsUsed || 0, reasons: replay.reasons };
  }, color);
  // Validate both bind-group compatibility and actual contents. Rounding
  // produces 128, 64 and 191 for the three normalized depth values.
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.draws).toBe(4);
  expect(result.defaults).toBe(0);
  expect(result.pixel).toEqual([128, 64, 191, 255]);
});
