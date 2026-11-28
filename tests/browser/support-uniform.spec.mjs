import { test, expect } from '@playwright/test';

test('translated support uniforms use unit render scales independently of guest banks', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { supportBufferLayout } = await import('/runtime/web/gpu-support.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    // This is the generated WGSL schema. Its array stride is 4, not MSL's 16.
    const structure = `struct Support { alpha:u32, bgra:array<u32,8>, inverse:vec4<f32>,
      viewport:vec4<f32>, count:i32, scales:array<f32,73>, reserved:vec4<i32>, flags:i32, }`;
    const vs = `${structure}
      @group(0) @binding(4) var<uniform> support_buffer:Support;
      @vertex fn main(@builtin(vertex_index) i:u32)->@builtin(position) vec4<f32>{
        let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
        return vec4(p[i]/support_buffer.scales[72],0.,1.);}`;
    const ps = `${structure}
      @group(0) @binding(1) var<uniform> support_buffer:Support;
      @fragment fn main()->@location(0) vec4<f32>{return vec4(
        0.25/support_buffer.scales[0],0.5/support_buffer.scales[36],
        support_buffer.scales[72],1f-f32(support_buffer.count));}`;
    const replay = new NvnReplayer({getGpu:()=>({device,format:'rgba8unorm'}),
      compiled:new Map([['v',{code:vs}],['p',{code:ps}]]),
      pipelines:new Map([[1,{vs:'v',ps:'p'}]]),getManifest:()=>({shaders:{}})});
    let guestReads = 0;
    replay.guestBuffer = () => { guestReads++;throw Error('support uniform borrowed guest data'); };
    const pkt = {prog:1,prim:4,va:[],vs:[],ub:[{stage:0,idx:0,addr:64,size:65536}]};
    const pipe = await replay.pipelineFor(pkt,{left:1});
    const cache = new Map(), bg = replay.bindGroup(device,pipe,pkt,cache);
    const target = device.createTexture({size:[2,2],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer = device.createBuffer({size:512,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder = device.createCommandEncoder();
    const pass = encoder.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[2,2]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const pixel = [...new Uint8Array(buffer.getMappedRange(),0,4)];
    const result = {errors,pixel,guestReads,uniforms:replay.uniforms,
      layout:supportBufferLayout(vs,'Support'),
      unknown:supportBufferLayout(vs.replace('array<f32,73>','array<f32,74>'),'Support')};
    buffer.unmap();buffer.destroy();target.destroy();
    for(const value of cache.values())value.destroy();device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([64,128,255,255]);
  expect(r.guestReads).toBe(0);expect(r.uniforms.support).toBe(2);
  expect(r.uniforms.unreflected).toBe(0);expect(r.unknown).toBe(null);
  expect(r.layout).toEqual({scaleOffset:84,scaleStride:4,scaleCount:73});
});
