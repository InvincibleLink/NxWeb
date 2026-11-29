import {test,expect} from '@playwright/test';

test('explicit uniform LOD reads disjoint 3D mips without changing its sampling base',async({page})=>{
  await page.goto('/health');
  const result=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',(e)=>errors.push(e.error.message));
    const vs=`@vertex fn main(@builtin(vertex_index) i:u32)->@builtin(position) vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`struct Params {values:array<vec4<f32>,4096>,}
      @group(0) @binding(0) var<uniform> params:Params;
      @group(0) @binding(1) var image:texture_3d<f32>;
      @group(0) @binding(2) var smp:sampler;
      @fragment fn main()->@location(0) vec4<f32>{
        let level=params.values[15i][0i];
        return textureSampleLevel(image,smp,vec3<f32>(0.5),level);}`;
    const pixels=[],ranges=[];
    for(const [lod,target] of [[0,1],[1,2],[0.5,2]]){
      const heap=new Uint8Array(16384);new DataView(heap.buffer).setFloat32(4096+240,lod,true);
      const replay=new NvnReplayer({getGpu:()=>({device}),
        getModule:()=>({HEAPU8:heap,_nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:(lo)=>lo}),
        compiled:new Map([['v',{code:vs}],['p',{code:ps}]]),getManifest:()=>({shaders:{p:{
          resources:[{binding:0,old_binding:2,cbuf_slot:3},{binding:1,old_binding:1,texture_slot:0}],
          samplers:{1:2}}}})});
      let samplerReads=0;
      replay.samplerState=()=>({minf:4,magf:1,ws:0,wt:0,wr:0,cmp:0,cmpfn:2,lodMin:0,
        lodMax:++samplerReads===1?32:0,aniso:1});
      const upload=replay.guestBuffer.bind(replay);
      replay.guestBuffer=(...args)=>{
        const buffer=upload(...args);
        // Guest memory can change immediately after the bytes were uploaded.
        new DataView(heap.buffer).setFloat32(4096+240,2,true);return buffer;
      };
      replay.textureDesc=(_handle,serial)=>({guest:8192,target:2,width:4,height:4,depth:4,levels:3,
        samples:1,format:1,view:serial===2?{baseLevel:target,levels:1,minLayer:0,layers:1}:{}});
      const storage=replay.targetTexture(device,1);
      for(let level=0;level<3;level++){
        const n=4>>level;
        device.queue.writeTexture({texture:storage.tex,mipLevel:level},new Uint8Array(n*n*n).fill(64+64*level),
          {bytesPerRow:n,rowsPerImage:n},[n,n,n]);
      }
      const pipe={...await createPipeline(device,{code:vs},{code:ps},{format:'r8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
      const bg=replay.bindGroup(device,pipe,{prog:1,ub:[{stage:1,idx:0,addr:4096,size:256}],
        tex:[{stage:1,idx:0,handle:1,serial:1}],rtsnap:[2]},new Map());
      const enc=device.createCommandEncoder(),buffer=device.createBuffer({size:256,
        usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const pass=enc.beginRenderPass({colorAttachments:[{view:replay.attachmentView(storage,2),depthSlice:0,
        loadOp:'load',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
      enc.copyTextureToBuffer({texture:storage.tex,mipLevel:target},{buffer,bytesPerRow:256},[1,1,1]);
      device.queue.submit([enc.finish()]);await buffer.mapAsync(GPUMapMode.READ);
      pixels.push(new Uint8Array(buffer.getMappedRange())[0]);
      ranges.push(replay.feedbackDiagnostics[0]?.sampledRange);
      buffer.unmap();buffer.destroy();storage.tex.destroy();
    }
    device.destroy();return {errors,pixels,ranges};
  });
  expect(result.errors).toEqual([]);expect(result.pixels).toEqual([64,128,96]);
  expect(result.ranges.map((r)=>[r.baseMipLevel,r.mipLevelCount])).toEqual([[0,1],[0,2],[0,2]]);
});

test('LOD analysis retains full views for unknown data flow or texture queries',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {explicitTextureLods,sampledMipLimit}=await import('/runtime/web/gpu-texture-lod.js');
    const shader=`struct Params {values:array<vec4<f32>,4096>,}
      @group(0) @binding(0) var<uniform> params:Params;
      @group(0) @binding(1) var image:texture_3d<f32>;
      @group(0) @binding(2) var smp:sampler;
      @fragment fn main()->@location(0) vec4<f32>{
        let level=params.values[15i][0i];
        return textureSampleLevel(image,smp,vec3<f32>(0.5),level);}`;
    const analyze=(code)=>explicitTextureLods(code,'image','texture_3d<f32>');
    return {uniform:analyze(shader),literal:analyze(shader.replace(',level)',',0.5)')),
      rejected:[
        shader.replace('let level=', 'let unused=textureNumLevels(image);let level='),
        shader.replace('textureSampleLevel','textureSample').replace(',level)',')'),
        shader.replace(',level)',',level+1f)'),
        shader+'\nfn other(level:f32)->f32{return level;}',
        shader.replace('struct Params {','struct Params {padding:u32,'),
        shader.replace('[15i]','[u32(params.values[0i][0i])]'),
      ].map(analyze),limits:[sampledMipLimit([{value:0}],6),sampledMipLimit([{value:0.5}],6),
        sampledMipLimit([{value:4,min:0,max:0}],6),sampledMipLimit([{value:NaN}],6)]};
  });
  expect(r.uniform).toEqual([{kind:'uniform',name:'params',offset:240,sampler:'smp'}]);
  expect(r.literal).toEqual([{kind:'constant',value:0.5,sampler:'smp'}]);
  expect(r.rejected).toEqual([null,null,null,null,null,null]);expect(r.limits).toEqual([1,2,1,null]);
});
