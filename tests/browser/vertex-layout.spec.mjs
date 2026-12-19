import {test,expect} from '@playwright/test';

test('shader-declared fallback vertex inputs retain their byte widths',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const vs=`struct Out{@builtin(position)pos:vec4<f32>,@location(0)color:vec4<f32>}
      @vertex fn main(@location(0)pos:vec2<f32>,@location(1)color:vec4<f32>)->Out{
        return Out(vec4(pos,0.,1.),color);}`;
    const ps='@fragment fn main(@location(0)color:vec4<f32>)->@location(0)vec4<f32>{return color;}';
    const replay=new NvnReplayer({getGpu:()=>({device,format:'rgba8unorm'}),
      pipelines:new Map([[1,{vs:'v',ps:'p'}]]),compiled:new Map([['v',{code:vs}],['p',{code:ps}]])});
    const pipe=await replay.pipelineFor({prog:1,prim:4,va:[],vs:[]},{left:1});
    if(!pipe){device.destroy();return {pipelineErrors:replay.pipelineErrors};}
    const vertices=device.createBuffer({size:72,usage:GPUBufferUsage.VERTEX,mappedAtCreation:true});
    new Float32Array(vertices.getMappedRange()).set([
      -1,-1,0,1,0,1, 3,-1,0,1,0,1, -1,3,0,1,0,1]);vertices.unmap();
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const readback=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setVertexBuffer(0,vertices);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture},{buffer:readback,bytesPerRow:256},[1,1,1]);
    device.queue.submit([encoder.finish()]);await readback.mapAsync(GPUMapMode.READ);
    const result={errors,pixel:[...new Uint8Array(readback.getMappedRange(),0,4)],stride:pipe.buffers[0].arrayStride};
    readback.unmap();vertices.destroy();texture.destroy();readback.destroy();device.destroy();return result;
  });
  expect(r.pipelineErrors).toBeUndefined();expect(r.errors).toEqual([]);
  expect(r.stride).toBe(24);expect(r.pixel).toEqual([0,255,0,255]);
});

test('packed signed 10:10:10:2 vertices preserve half UVs, source strides and cache identity',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {repackVertexStream}=await import('/runtime/web/gpu-vertex.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const heap=new Uint8Array(4096),view=new DataView(heap.buffer);
    new Float32Array(heap.buffer,1024,9).set([-1,-1,0,3,-1,0,-1,3,0]);
    const vs=`struct Out{@builtin(position)pos:vec4<f32>,@location(0)normal:vec4<f32>}
      @vertex fn main(@location(0)pos:vec4<f32>,@location(1)normal:vec4<f32>,@location(8)uv:vec4<f32>)->Out{
        return Out(vec4(pos.xy*uv.x*2.,pos.z+uv.z,pos.w*uv.w),normal*.5+.5);}`;
    const ps='@fragment fn main(@location(0)normal:vec4<f32>)->@location(0)vec4<f32>{return normal;}';
    const replay=new NvnReplayer({getGpu:()=>({device,format:'rgba8unorm'}),
      getModule:()=>({HEAPU8:heap,_nx_nvn_g2p:lo=>lo,_nx_nvn_mem_addr:()=>0}),
      pipelines:new Map([[1,{vs:'v',ps:'p'}]]),compiled:new Map([['v',{code:vs}],['p',{code:ps}]])});
    const va=[];va[0]=0x22;va[1]=(5<<27)|0x69;va[8]=(5<<27)|(8<<8)|0x11;
    const streams=[];streams[0]=12;streams[5]=16;
    const vb=[];vb[0]={addr:1024,size:36};vb[5]={addr:2048,size:44};
    const pkt={prog:1,prim:4,va,vs:streams,vb,count:3,first:0,instances:1,ub:[],tex:[],vp:[],sc:[]};
    const pixels=[];let prefixPreserved=true,rejected=0;
    for(const [caseIndex,components] of [[-512,0,511,-2],[-511,255,-1,1],[0,-512,-511,0],[-512,0,511,-2]].entries()){
      const offset=caseIndex===1?4:0;pkt.va[1]=(5<<27)|(offset<<8)|0x69;
      const [x,y,z,w]=components,packed=((x&1023)|((y&1023)<<10)|((z&1023)<<20)|((w&3)<<30))>>>0;
      const vertexCount=caseIndex===3?8:3;
      if(caseIndex===3){
        pkt.indexed=true;pkt.itype=1;pkt.indexAddr=3072;
        new Uint16Array(heap.buffer,3072,3).set([7,5,6]);
        new Float32Array(heap.buffer,1024+5*12,9).set([-1,-1,0,3,-1,0,-1,3,0]);
        vb[0].size=96;vb[5].size=1024;
      }
      for(let i=0;i<vertexCount;i++){
        view.setUint32(2048+i*16,0xffffffff,true);view.setUint32(2048+i*16+offset,packed,true);
        view.setUint16(2048+i*16+8,0x3800,true);view.setUint16(2048+i*16+10,0x3c00,true);
      }
      const pipe=await replay.pipelineFor(pkt,{left:2});
      if(!pipe){device.destroy();return {pipelineErrors:replay.pipelineErrors};}
      const plan=pipe.buffers.find(b=>b.slot===5),source=heap.slice(2048,2092);
      const expanded=repackVertexStream(source,plan);
      for(let i=0;i<3;i++)for(let j=0;j<Math.min(16,source.length-i*16);j++)
        prefixPreserved&&=expanded[i*32+j]===source[i*16+j];
      try{repackVertexStream(source,plan,32);}catch{rejected++;}
      replay.bindGroup=()=>device.createBindGroup({layout:pipe.pipeline.getBindGroupLayout(0),entries:[]});
      const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
      const readback=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const encoder=device.createCommandEncoder();
      const pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
      replay.drawPacket(pass,{p:pkt,pipe},device,new Map(),{canvasW:1,canvasH:1});pass.end();
      encoder.copyTextureToBuffer({texture},{buffer:readback,bytesPerRow:256},[1,1,1]);
      device.queue.submit([encoder.finish()]);await readback.mapAsync(GPUMapMode.READ);
      pixels.push([...new Uint8Array(readback.getMappedRange(),0,4)]);
      prefixPreserved&&=heap.slice(2048,2092).every((v,i)=>v===source[i]);
      readback.unmap();readback.destroy();texture.destroy();
    }
    const result={pixels,errors,prefixPreserved,rejected,cacheEntries:replay.pipeCache.size,draws:replay.draws,
      convertedStreams:replay.convertedVertexStreams,convertedVertices:replay.convertedVertices};
    device.destroy();return result;
  });
  expect(r.pipelineErrors).toBeUndefined();expect(r.errors).toEqual([]);
  expect(r.pixels).toEqual([[0,128,255,0],[0,191,127,255],[128,0,0,128],[0,128,255,0]]);
  expect(r.prefixPreserved).toBe(true);expect(r.rejected).toBe(4);
  expect(r.cacheEntries).toBe(2);expect(r.draws).toBe(4);
  expect(r.convertedStreams).toBe(4);expect(r.convertedVertices).toBe(17);
});

test('packed byte indices retain their integer bits in float shader registers',async({page})=>{
  await page.goto('/health');
  const results=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    // Use the same input and output location to catch accidental rewrites
    // of the interface between the vertex and fragment stages.
    const vs=`struct Out{@builtin(position)pos:vec4<f32>,@location(6)color:vec4<f32>}
      @vertex fn main(@location(6) ids:vec4<f32>,@builtin(vertex_index) i:u32)->Out{
        let pos=array(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3));
        let idx=bitcast<vec4<u32>>(ids);
        return Out(vec4f(pos[i],0,1),vec4f(vec3f(idx.xyz)/255.,1.));}`;
    const ps='@fragment fn main(@location(6)color:vec4<f32>)->@location(0)vec4<f32>{return color;}';
    const replay=new NvnReplayer({getGpu:()=>({device,format:'rgba8unorm'}),
      pipelines:new Map([[1,{vs:'v',ps:'p'}]]),compiled:new Map([['v',{code:vs}],['p',{code:ps}]])});
    const vertices=device.createBuffer({size:12,usage:GPUBufferUsage.VERTEX,mappedAtCreation:true});
    // The third byte is padding for x2 and a real index for x4.
    new Uint8Array(vertices.getMappedRange()).set([7,254,129,0,7,254,129,0,7,254,129,0]);
    vertices.unmap();
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const read=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const pixels=[];
    for(const format of [0x0f,0x27]){
      const va=[];va[6]=format;
      const pipe=await replay.pipelineFor({prog:1,prim:4,va,vs:[4]},{left:1});
      if(!pipe)break;
      const enc=device.createCommandEncoder();
      const pass=enc.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.setVertexBuffer(0,vertices);pass.draw(3);pass.end();
      enc.copyTextureToBuffer({texture},{buffer:read,bytesPerRow:256},[1,1,1]);
      device.queue.submit([enc.finish()]);await read.mapAsync(GPUMapMode.READ);
      pixels.push([...new Uint8Array(read.getMappedRange(),0,4)]);read.unmap();
    }
    device.destroy();
    return {pixels,errors:replay.pipelineErrors};
  });
  expect(results.errors).toEqual([]);
  expect(results.pixels).toEqual([[7,254,0,255],[7,254,129,255]]);
});
