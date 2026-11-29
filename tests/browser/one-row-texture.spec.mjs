import {test,expect} from '@playwright/test';

test('NVN 1D lookup images use the one-row 2D representation expected by translated shaders',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {texLayout}=await import('/runtime/web/nvn-texture.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const desc={guest:8192,host:8192,target:0,width:4,height:1,depth:1,levels:1,
      format:0x25,flags:0,samples:1,view:{}};
    const heap=new Uint8Array(16384);
    for(let i=0;i<texLayout(desc).size;i++)heap[8192+i]=[32,128,224,255][i%4];
    const replay=new NvnReplayer({getGpu:()=>({device}),getModule:()=>({HEAPU8:heap}),
      getManifest:()=>({shaders:{p:{resources:[{binding:0,old_binding:1,texture_slot:0}]}}})});
    replay.textureDesc=()=>desc;
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`@group(0) @binding(0)var lookup:texture_2d<f32>;
      @fragment fn main()->@location(0)vec4<f32>{return textureLoad(lookup,vec2<i32>(2,0),0);}`;
    const pipe={...await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
    const bg=replay.bindGroup(device,pipe,{prog:1,ub:[],tex:[{stage:1,idx:0,handle:1,serial:1}]},new Map());
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const enc=device.createCommandEncoder();const pass=enc.beginRenderPass({colorAttachments:[
      {view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    enc.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1,1]);
    device.queue.submit([enc.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const entry=[...replay.store.values()][0];const result={errors,
      pixel:[...new Uint8Array(buffer.getMappedRange(),0,4)],shape:[entry.tex.dimension,entry.tex.width,entry.tex.height]};
    buffer.unmap();buffer.destroy();texture.destroy();entry.tex.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.shape).toEqual(['2d',4,1]);expect(r.pixel).toEqual([32,128,224,255]);
});
