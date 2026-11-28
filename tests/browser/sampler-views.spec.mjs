import { test, expect } from '@playwright/test';

test('Maxwell cube-array and 2D instructions read compatible views of the bound cube', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { createPipeline } = await import('/runtime/web/gpu-shader.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const replay = new NvnReplayer({ getGpu: () => ({device}), getModule: () => null, getManifest: () => ({shaders:{p:{
      resources:[{binding:0,old_binding:1,texture_slot:0},{binding:1,old_binding:2,texture_slot:0}],
    }}}) });
    const desc = {guest:8192,target:8,width:8,height:8,depth:6,levels:3,samples:1,format:0x25,
      view:{baseLevel:1,levels:1,minLayer:0,layers:6}};
    replay.textureDesc = (_handle, serial) => serial === 1 ? desc :
      {...desc,view:{...desc.view,minLayer:3,layers:1}};
    const storage = replay.targetTexture(device,1);
    const encoder = device.createCommandEncoder();
    for (const [serial,color] of [[1,{r:1,g:0,b:0,a:1}],[2,{r:0,g:1,b:0,a:1}]])
      encoder.beginRenderPass({colorAttachments:[{view:replay.attachmentView(storage,serial),
        loadOp:'clear',storeOp:'store',clearValue:color}]}).end();
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32)->@builtin(position) vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps = `@group(0) @binding(0) var cube:texture_cube_array<f32>;
      @group(0) @binding(1) var face:texture_2d<f32>;
      @group(0) @binding(2) var smp:sampler;
      @fragment fn main(@builtin(position) p:vec4<f32>)->@location(0) vec4<f32>{
        if(p.x<1f){return textureLoad(face,vec2<i32>(0),0);}
        return textureSampleLevel(cube,smp,vec3(0.,-1.,0.),0i,0f);}`;
    const pipe = {...await createPipeline(device,{code:vs},{code:ps},
      {format:'rgba8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
    const bg = replay.bindGroup(device,pipe,{prog:1,ub:[],tex:[{stage:1,idx:0,handle:1,serial:1}]},new Map());
    const target = device.createTexture({size:[2,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer = device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const pass = encoder.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[2,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixels = [...new Uint8Array(buffer.getMappedRange(),0,8)];
    const cube = replay.textureFor(device,1,1,'cube-array'), face = replay.textureFor(device,1,1,'2d');
    const volume = device.createTexture({size:[2,2,2],dimension:'3d',format:'rgba8unorm',
      usage:GPUTextureUsage.TEXTURE_BINDING});
    const incompatible = replay.sampledView({tex:volume},
      {target:2,width:2,height:2,depth:2,levels:1},'2d');
    const result = {errors,pixels,fits:replay.textureViewFits,
      shared:cube.tex===face.tex && face.tex===storage.tex,
      incompatible:incompatible.viewDimension,diagnostics:replay.bindingDiagnostics};
    buffer.unmap();buffer.destroy();target.destroy();volume.destroy();storage.tex.destroy();device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([255,0,0,255,0,255,0,255]);
  expect(r.shared).toBe(true);expect(r.fits).toBe(2);expect(r.incompatible).toBe('3d');
  expect(r.diagnostics).toEqual([]);
});
