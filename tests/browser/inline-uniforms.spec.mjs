import {test,expect} from '@playwright/test';

test('draws sharing one guest UBO retain distinct inline update versions',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async(modulePath)=>{
    const {NvnReplayer}=await import(modulePath);
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const heap=new Uint8Array(16384);new DataView(heap.buffer).setFloat32(4096,0.75,true);
    const replay=new NvnReplayer({getGpu:()=>({device}),getModule:()=>({HEAPU8:heap,
      _nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:lo=>lo}),getManifest:()=>({shaders:{p:{
      resources:[{binding:0,old_binding:0,cbuf_slot:3}]}}})});
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`struct Params{values:array<vec4<f32>,4096>,}
      @group(0) @binding(0)var<uniform> params:Params;
      @fragment fn main()->@location(0)vec4<f32>{return vec4(params.values[0].x,0.,0.,1.);}`;
    const pipe={...await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
    const target=device.createTexture({size:[2,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);const cache=new Map();
    for(let i=0;i<2;i++){
      const bytes=new Uint8Array(256);new DataView(bytes.buffer).setFloat32(0,(i+1)*0.25,true);
      const bg=replay.bindGroup(device,pipe,{seq:i+1,prog:1,tex:[],
        ub:[{stage:1,idx:0,addr:4096,size:256,snapshot:{version:i+1,bytes}}]},cache);
      pass.setViewport(i,0,1,1,0,1);pass.setBindGroup(0,bg);pass.draw(3);
    }
    pass.end();encoder.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[2,1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={errors,pixels:[...new Uint8Array(buffer.getMappedRange(),0,8)],buffers:cache.size};
    buffer.unmap();buffer.destroy();target.destroy();for(const b of cache.values())b.destroy();device.destroy();return result;
  },process.env.NXWEB_REPLAY_TEST_MODULE||'/runtime/web/nvn-replay.js');
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([64,0,0,255,128,0,0,255]);expect(r.buffers).toBe(2);
});
