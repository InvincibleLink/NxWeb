import { test, expect } from '@playwright/test';

test('explicit window present uploads its image instead of blitting the last 3D target',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {texLayout}=await import('/runtime/web/nvn-texture.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const canvas=device.createTexture({size:[2,2],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const gpu={device,format:'rgba8unorm',canvasW:2,canvasH:2,ctx:{getCurrentTexture:()=>canvas}};
    const heap=new Uint8Array(65536);
    const windowDesc={guest:0x9000,host:8192,target:1,width:2,height:2,depth:1,
      levels:1,samples:1,format:0x25,flags:0,view:{}};
    for(let i=0;i<texLayout(windowDesc).size;i++)heap[8192+i]=[0,255,0,255][i%4];
    const module={HEAPU8:heap,_nx_nvn_present_storage_lo:()=>0x9000,_nx_nvn_present_snapshot:()=>2};
    const replay=new NvnReplayer({getGpu:()=>gpu,getModule:()=>module});
    replay.textureDesc=(_handle,serial)=>serial===2?windowDesc:
      {guest:0x4000,target:2,width:4,height:4,depth:4,levels:1,samples:1,format:0x25,view:{}};
    replay.pipelineFor=async()=>({});replay.drawPacket=()=>{};
    await replay.render([{rtsnap:[1],depthsnap:0}],[0,0,1,1]);
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder();
    encoder.copyTextureToBuffer({texture:canvas},{buffer,bytesPerRow:256},[1,1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={errors,pixel:[...new Uint8Array(buffer.getMappedRange(),0,4)],
      blits:replay.blits,storage:replay.store.size,uploaded:replay.texUploaded};
    buffer.unmap();buffer.destroy();canvas.destroy();
    for(const e of replay.store.values())e.tex.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([0,255,0,255]);
  expect(r.blits).toBe(1);expect(r.storage).toBe(2);expect(r.uploaded).toBe(1);
});

test('fallback present blits the recorded cube attachment face and mip', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const canvas = device.createTexture({size:[2,2],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const gpu = {device,format:'rgba8unorm',canvasW:2,canvasH:2,
      ctx:{getCurrentTexture:()=>canvas}};
    const logs = [];
    const replay = new NvnReplayer({getGpu:()=>gpu,getModule:()=>({HEAPU8:new Uint8Array(65536)}),push:(s)=>logs.push(s)});
    replay.textureDesc = () => ({guest:8192,target:8,width:4,height:4,depth:6,levels:2,
      samples:1,format:0x25,view:{baseLevel:1,levels:1,minLayer:3,layers:1}});
    // Isolate attachment selection, clear and present from guest vertex data.
    replay.pipelineFor = async () => ({});
    replay.drawPacket = () => {};
    await replay.render([{rtsnap:[1],depthsnap:0}], [0.25,0.5,1,1]);
    const buffer = device.createBuffer({size:512,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({texture:canvas},{buffer,bytesPerRow:256},[2,2]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(buffer.getMappedRange(),0,4)];
    const result = {errors,pixel,blits:replay.blits,reasons:replay.reasons,storage:replay.store.size,logs};
    buffer.unmap();buffer.destroy();canvas.destroy();
    for(const entry of replay.store.values())entry.tex.destroy();device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([64,128,255,255]);
  expect(r.blits).toBe(1);expect(r.reasons).toEqual({});expect(r.storage).toBe(1);
});
