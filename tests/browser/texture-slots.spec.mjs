import { test, expect } from '@playwright/test';

test('reflected sparse texture slot selects the correct resource and sampler', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { createPipeline } = await import('/runtime/web/gpu-shader.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32)->@builtin(position) vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.)); return vec4(p[i],0.,1.);}`;
    const ps = `@group(0) @binding(1) var image:texture_2d<f32>;
      @group(0) @binding(2) var smp:sampler;
      @fragment fn main()->@location(0) vec4<f32>{return textureSampleLevel(image,smp,vec2(0.5),0f);}`;
    const pipe = { ...await createPipeline(device, {code:vs}, {code:ps},
      {format:'rgba8unorm',vertexBuffers:[]}), vs:'v', ps:'p' };
    const tex = device.createTexture({size:[1,1],format:'rgba8unorm',
      usage:GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.COPY_DST});
    device.queue.writeTexture({texture:tex},new Uint8Array([10,20,30,255]),{bytesPerRow:4},[1,1]);
    const used = [];
    const replay = new NvnReplayer({getGpu:()=>({device}),getModule:()=>null,
      getManifest:()=>({shaders:{p:{resources:[{binding:1,old_binding:9,texture_slot:5},
        {binding:2,old_binding:0x7fffffff,kind:'sampler'}],samplers:{9:2}}}})});
    replay.textureDesc = () => ({target:1,width:1,height:1,depth:1});
    replay.textureFor = (_d,h) => { used.push(h); if(h!==55)throw Error('selected ordinal decoy'); return {view:tex.createView()}; };
    const bg = replay.bindGroup(device,pipe,{prog:1,ub:[],tex:[
      {stage:1,idx:0,handle:99},{stage:1,idx:5,handle:55}]},new Map());
    const target=device.createTexture({size:[1,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixel=[...new Uint8Array(buffer.getMappedRange(),0,4)];
    buffer.unmap();buffer.destroy();tex.destroy();target.destroy();device.destroy();
    return {errors,used,pixel};
  });
  expect(r.errors).toEqual([]);expect(r.used).toEqual([55]);expect(r.pixel).toEqual([10,20,30,255]);
});
