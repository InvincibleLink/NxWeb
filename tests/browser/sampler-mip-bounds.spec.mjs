import {test,expect} from '@playwright/test';

test('sampler range analysis rejects texture loads, queries and aliased handles',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {sampledTextureSamplers}=await import('/runtime/web/gpu-texture-lod.js');
    const code=`@group(0) @binding(0)var image:texture_2d<f32>;
      @group(0) @binding(1)var smp:sampler;
      @fragment fn main()->@location(0)vec4<f32>{return textureSample(image,smp,vec2(0.5));}`;
    const analyze=s=>sampledTextureSamplers(s,'image');
    return {sample:analyze(code),biased:analyze(code.replace('textureSample(image,smp,vec2(0.5))',
      'textureSampleBias(image,smp,vec2(0.5),1f)')),
      rejected:[code.replace('return textureSample','let n=textureNumLevels(image);return textureSample'),
        code.replace('return textureSample','let p=textureLoad(image,vec2(0i),2i);return textureSample'),
        code.replace('return textureSample','check(image);return textureSample')].map(analyze)};
  });
  expect(r.sample).toEqual(['smp']);expect(r.biased).toEqual(['smp']);expect(r.rejected).toEqual([null,null,null]);
});

test('implicit array samples retain sampler-clamped mips separately from the writable mip',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`@group(0) @binding(0)var image:texture_2d_array<f32>;
      @group(0) @binding(1)var smp:sampler;
      @fragment fn main(@builtin(position)p:vec4<f32>)->@location(0)vec4<f32>{
        return textureSample(image,smp,p.xy/2f,0i);}`;
    const pixels=[],ranges=[],kinds=[];
    for(const [lod,minf] of [[1,3],[0.5,5]]){
      const replay=new NvnReplayer({getGpu:()=>({device}),getModule:()=>null,
        compiled:new Map([['v',{code:vs}],['p',{code:ps}]]),getManifest:()=>({shaders:{p:{
          resources:[{binding:0,old_binding:1,texture_slot:0}],samplers:{1:1}}}})});
      replay.samplerState=()=>({minf,magf:1,ws:0,wt:0,wr:0,cmp:0,cmpfn:2,lodMin:lod,lodMax:lod,aniso:1});
      replay.textureDesc=(_handle,serial)=>({guest:8192,target:4,width:8,height:8,depth:2,levels:3,
        samples:1,format:1,view:serial===2?{baseLevel:2,levels:1,minLayer:1,layers:1}:{}});
      const store=replay.targetTexture(device,1);
      for(let mip=0;mip<3;mip++){
        const n=8>>mip;device.queue.writeTexture({texture:store.tex,mipLevel:mip},
          new Uint8Array(n*n*2).fill(64+mip*64),{bytesPerRow:n,rowsPerImage:n},[n,n,2]);
      }
      const pipe={...await createPipeline(device,{code:vs},{code:ps},{format:'r8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
      const bg=replay.bindGroup(device,pipe,{prog:1,ub:[],tex:[{stage:1,idx:0,handle:1,serial:1}],rtsnap:[2]},new Map());
      const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const enc=device.createCommandEncoder();const pass=enc.beginRenderPass({colorAttachments:[
        {view:replay.attachmentView(store,2),loadOp:'load',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
      enc.copyTextureToBuffer({texture:store.tex,mipLevel:2,origin:[0,0,1]},
        {buffer,bytesPerRow:256},[1,1,1]);device.queue.submit([enc.finish()]);
      await buffer.mapAsync(GPUMapMode.READ);pixels.push(new Uint8Array(buffer.getMappedRange())[0]);
      ranges.push(replay.feedbackDiagnostics[0]?.sampledRange);
      kinds.push(replay.feedbackDiagnostics[0]?.mipLimit?.kind);
      buffer.unmap();buffer.destroy();store.tex.destroy();
    }
    device.destroy();return {errors,pixels,ranges,kinds};
  });
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([128,96]);
  expect(r.ranges.map(x=>[x.baseMipLevel,x.mipLevelCount])).toEqual([[0,2],[0,2]]);
  expect(r.kinds).toEqual(['sampler-clamp','sampler-clamp']);
});
