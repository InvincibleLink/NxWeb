import { test, expect } from '@playwright/test';

test('canvas survives an asynchronous target probe after the frame is submitted', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 2; document.body.append(canvas);
    const ctx = canvas.getContext('webgpu'), format = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({device,format,alphaMode:'opaque'});
    const replay = new NvnReplayer({getGpu:()=>({device,ctx,format,canvasW:2,canvasH:2}),
      getModule:()=>({HEAPU8:new Uint8Array(65536)})});
    replay.textureDesc = () => ({guest:8192,target:1,width:2,height:2,depth:1,
      levels:1,samples:1,format:0x25,view:{}});
    replay.pipelineFor = async () => ({});
    replay.drawPacket = () => {};
    replay.frames = 119; // The next frame must take the actual readback path.
    const probe = replay.probeTarget.bind(replay);
    let probes = 0;
    replay.probeTarget = async (...args) => {
      probes++;
      await new Promise((resolve) => setTimeout(resolve,20));
      await probe(...args);
    };
    await replay.render([{rtsnap:[1],depthsnap:0}],[0.25,0.5,1,1]);
    const target = [...replay.store.values()][0];
    const buffer = device.createBuffer({size:512,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({texture:target.tex},{buffer,bytesPerRow:256},[2,2]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(buffer.getMappedRange(),0,4)];
    await device.queue.onSubmittedWorkDone();
    const result = {errors,pixel,probes,frames:replay.frames,reasons:replay.reasons};
    buffer.unmap();buffer.destroy();target.tex.destroy();ctx.unconfigure();canvas.remove();device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([64,128,255,255]);
  expect(r.probes).toBe(1);expect(r.frames).toBe(120);expect(r.reasons).toEqual({});
});
