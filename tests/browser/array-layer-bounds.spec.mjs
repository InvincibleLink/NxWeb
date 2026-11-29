import {test,expect} from '@playwright/test';

const vs=`struct Params {values:array<vec4<f32>,4096>,}
  struct VertexOut {@location(0) coords:vec4<f32>,@builtin(position) position:vec4<f32>,}
  @group(0) @binding(0)var<uniform> params:Params;
  var<private> outputCoords:vec4<f32>;
  fn fill(){outputCoords[0i]=0.5f;outputCoords[1i]=0.5f;
    let which=params.values[3i][2i];outputCoords[2i]=which;outputCoords[3i]=1f;}
  @vertex fn main(@builtin(vertex_index) index:u32)->VertexOut{
    fill();let selected=outputCoords;
    let positions=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
    return VertexOut(selected,vec4(positions[index],0.,1.));}`;
const ps=`@group(0) @binding(0)var image:texture_2d_array<f32>;
  @group(0) @binding(1)var smp:sampler;
  var<private> received:vec4<f32>;
  fn shade()->vec4<f32>{let layer=received[2i];
    let xyz=vec3<f32>(received.x,received.y,f32(bitcast<i32>(clamp(u32(max(round(layer),0f)),0u,65535u))));
    let safe=select(xyz,vec3<f32>(0f,0f,0f),(xyz!=xyz));
    return textureSampleLevel(image,smp,vec2(safe.x,safe.y),i32(safe.z),0f);}
  @fragment fn main(@location(0) coordIn:vec4<f32>)->@location(0)vec4<f32>{received=coordIn;return shade();}`;

test('constant uniform varyings bound array layers without changing their base or shader index',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async({modulePath,vs,ps})=>{
    const {NvnReplayer}=await import(modulePath);
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const pixels=[],ranges=[],rejected=[];
    for(const [layer,base,target,draw] of [[0,0,1,true],[1,0,2,true],[0,1,2,true],[0.5,0,1,false]]){
      const heap=new Uint8Array(16384);new DataView(heap.buffer).setFloat32(4096+56,layer,true);
      const replay=new NvnReplayer({getGpu:()=>({device}),getModule:()=>({HEAPU8:heap,
        _nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:lo=>lo}),compiled:new Map([['v',{code:vs}],['p',{code:ps}]]),
        getManifest:()=>({shaders:{v:{resources:[{binding:0,old_binding:0,cbuf_slot:3}]},
          p:{resources:[{binding:0,old_binding:1,texture_slot:0}],samplers:{1:1}}}})});
      const upload=replay.guestBuffer.bind(replay);
      replay.guestBuffer=(...args)=>{const buffer=upload(...args);
        new DataView(heap.buffer).setFloat32(4096+56,2,true);return buffer;};
      replay.textureDesc=(_handle,serial)=>({guest:8192,target:4,width:4,height:4,depth:4,levels:1,
        samples:1,format:1,view:serial===2?{baseLevel:0,levels:1,minLayer:target,layers:1}:
          {minLayer:base,layers:4-base}});
      const store=replay.targetTexture(device,1);
      const data=new Uint8Array(64);for(let i=0;i<data.length;i++)data[i]=64+32*Math.floor(i/16);
      device.queue.writeTexture({texture:store.tex},data,{bytesPerRow:4,rowsPerImage:4},[4,4,4]);
      const pipe={...await createPipeline(device,{code:vs},{code:ps},{format:'r8unorm',vertexBuffers:[]}),vs:'v',ps:'p'};
      const bg=replay.bindGroup(device,pipe,{prog:1,ub:[{stage:0,idx:0,addr:4096,size:256}],
        tex:[{stage:1,idx:0,handle:1,serial:1}],rtsnap:[2]},new Map());
      const note=replay.feedbackDiagnostics[0];
      if(!draw){rejected.push({limit:note.layerLimit,range:note.sampledRange});store.tex.destroy();continue;}
      const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const enc=device.createCommandEncoder();const pass=enc.beginRenderPass({colorAttachments:[
        {view:replay.attachmentView(store,2),loadOp:'load',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
      enc.copyTextureToBuffer({texture:store.tex,origin:[0,0,target]},
        {buffer,bytesPerRow:256},[1,1,1]);device.queue.submit([enc.finish()]);
      await buffer.mapAsync(GPUMapMode.READ);pixels.push(new Uint8Array(buffer.getMappedRange())[0]);
      ranges.push(note.sampledRange);buffer.unmap();buffer.destroy();store.tex.destroy();
    }
    device.destroy();return {errors,pixels,ranges,rejected};
  },{modulePath:process.env.NXWEB_REPLAY_TEST_MODULE||'/runtime/web/nvn-replay.js',vs,ps});
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([64,96,96]);
  expect(r.ranges.map(x=>[x.baseArrayLayer,x.arrayLayerCount])).toEqual([[0,1],[0,2],[1,1]]);
  expect(r.rejected[0].limit).toBeNull();expect(r.rejected[0].range.arrayLayerCount).toBe(4);
});

test('array range analysis rejects changed varyings, queries, layout changes and arithmetic',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async({vs,ps})=>{
    const {textureArrayLayerSources}=await import('/runtime/web/gpu-texture-layer.js');
    const analyze=(v,p)=>textureArrayLayerSources(v,p,'image');
    return {known:analyze(vs,ps),rejected:[
      [vs,ps.replace('return textureSample','let count=textureNumLayers(image);return textureSample')],
      [vs.replace('outputCoords[2i]=which;','outputCoords[2i]=which;outputCoords+=vec4(1f);'),ps],
      [vs,ps.replace('i32(safe.z)','i32(safe.z)+i32(1f)')],
      [vs,ps.replace('i32(safe.z)','bitcast<i32>(received.z)')],
      [vs,ps.replace('received=coordIn;','received=coordIn;received.z+=1f;')],
      [vs.replace('outputCoords[2i]=which;','outputCoords[u32(params.values[0i][0i])]=which;'),ps],
      [vs.replace('struct Params {','struct Params {padding:u32,'),ps],
      [vs,ps.replace('let xyz=','var xyz=').replace('let safe=','xyz.z+=1f;let safe=')],
      [vs.replace('outputCoords[2i]=which;','(outputCoords)[2i]=which+1f;'),ps],
      [vs.replace('outputCoords[2i]=which;','(outputCoords[2i])=which+1f;'),ps],
      [vs.replace('outputCoords[2i]=which;','outputCoords[2i]=which;let address=&(outputCoords[2i]);*address=which+1f;'),ps],
      [vs.replace('outputCoords[2i]=which;','outputCoords[2i]=which;(outputCoords)=vec4(2f);'),ps],
      [vs.replace('outputCoords[2i]=which;','outputCoords[2i]=which;(outputCoords).z=2f;'),ps],
      [vs,ps.replace('received=coordIn;','received=coordIn;(received)=vec4(2f);')],
    ].map(([v,p])=>analyze(v,p))};
  },{vs,ps});
  expect(r.known).toEqual([{kind:'constant',value:0},{kind:'uniform',name:'params',offset:56,stage:0}]);
  expect(r.rejected).toEqual(Array(14).fill(null));
});
