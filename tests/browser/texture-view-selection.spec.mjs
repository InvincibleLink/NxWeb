import { test, expect } from '@playwright/test';

test('one storage retains distinct sampled face and mip views', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { createPipeline } = await import('/runtime/web/gpu-shader.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const replay = new NvnReplayer({ getGpu: () => ({device}) });
    replay.textureDesc = (_handle, serial) => ({guest:8192,target:8,width:4,height:4,depth:1,
      levels:2,samples:1,format:0x25,view:{baseLevel:serial%2 ? 0:1,levels:1,
        minLayer:serial%2 ? 0:1,layers:1,target:serial>2 ? 1:null}});
    const storage = replay.targetTexture(device,1);
    const encoder = device.createCommandEncoder();
    for (const [serial,color] of [[1,{r:1,g:0,b:0,a:1}],[2,{r:0,g:1,b:0,a:1}]])
      encoder.beginRenderPass({colorAttachments:[{view:replay.attachmentView(storage,serial),
        loadOp:'clear',storeOp:'store',clearValue:color}]}).end();
    const a = replay.textureFor(device,1,3), b = replay.textureFor(device,1,4);
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32)->@builtin(position) vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps = `@group(0) @binding(0) var a:texture_2d<f32>;
      @group(0) @binding(1) var b:texture_2d<f32>;
      @fragment fn main(@builtin(position) p:vec4<f32>)->@location(0) vec4<f32>{
        if(p.x<1f){return textureLoad(a,vec2<i32>(0),0);}return textureLoad(b,vec2<i32>(0),0);}`;
    const pipe = await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]});
    const bg = device.createBindGroup({layout:pipe.bgl,entries:[
      {binding:0,resource:a.view},{binding:1,resource:b.view}]});
    const target = device.createTexture({size:[2,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer = device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const pass = encoder.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[2,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixels = [...new Uint8Array(buffer.getMappedRange(),0,8)];
    const shared = a.tex===b.tex && a.tex===storage.tex, distinct = a.view!==b.view;
    buffer.unmap();buffer.destroy();target.destroy();storage.tex.destroy();device.destroy();
    return {errors,pixels,shared,distinct};
  });
  expect(r.errors).toEqual([]);expect(r.shared).toBe(true);expect(r.distinct).toBe(true);
  expect(r.pixels).toEqual([255,0,0,255,0,255,0,255]);
});
