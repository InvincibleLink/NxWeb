import {test,expect} from '@playwright/test';

test('normalized-16 capability supports exact attachment pixels but requires unfilterable bindings',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const adapter=await navigator.gpu.requestAdapter();
    if(!adapter.features.has('texture-formats-tier1'))return {supported:false};
    const device=await adapter.requestDevice({requiredFeatures:['texture-formats-tier1']}),enabled=device.features.has('texture-formats-tier1');
    if(!enabled){device.destroy();return {supported:true,enabled};}
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const texture=device.createTexture({size:[2,2],format:'rgba16unorm',usage:
      GPUTextureUsage.TEXTURE_BINDING|GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_DST});
    const bytes=new Uint8Array(32),pixel=[255,255,0,128,0,64,255,255];
    for(let i=0;i<bytes.length;i++)bytes[i]=pixel[i%8];
    device.queue.writeTexture({texture},bytes,{bytesPerRow:16},[2,2,1]);
    device.pushErrorScope('validation');
    const filteringLayout=device.createBindGroupLayout({entries:[{binding:0,visibility:GPUShaderStage.FRAGMENT,
      texture:{sampleType:'float'}}]});
    device.createBindGroup({layout:filteringLayout,entries:[{binding:0,resource:texture.createView()}]});
    const filteringError=String((await device.popErrorScope())?.message||'');
    const layout=device.createBindGroupLayout({entries:[{binding:0,visibility:GPUShaderStage.FRAGMENT,
      texture:{sampleType:'unfilterable-float'}}]});
    const target=device.createTexture({size:[2,1],format:'rgba8unorm',
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`@group(0) @binding(0)var image:texture_2d<f32>;
      @fragment fn main()->@location(0)vec4<f32>{return textureLoad(image,vec2<i32>(0),0);}`;
    const pipeline=device.createRenderPipeline({layout:device.createPipelineLayout({bindGroupLayouts:[layout]}),
      vertex:{module:device.createShaderModule({code:vs}),entryPoint:'main'},
      fragment:{module:device.createShaderModule({code:ps}),entryPoint:'main',targets:[{format:'rgba8unorm'}]}});
    const bg=device.createBindGroup({layout,entries:[{binding:0,resource:texture.createView()}]});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const enc=device.createCommandEncoder();
    const sample=(x)=>{const p=enc.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'load',storeOp:'store'}]});
      p.setPipeline(pipeline);p.setViewport(x,0,1,1,0,1);p.setBindGroup(0,bg);p.draw(3);p.end();};
    sample(0);
    enc.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store',
      clearValue:{r:0.25,g:0.5,b:1,a:1}}]}).end();
    sample(1);enc.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256},[2,1,1]);
    device.queue.submit([enc.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={supported:true,enabled,errors,pixels:[...new Uint8Array(buffer.getMappedRange(),0,8)],
      format:texture.format,filteringError};
    buffer.unmap();buffer.destroy();target.destroy();texture.destroy();device.destroy();return result;
  });
  test.skip(!r.supported,'adapter does not advertise normalized-16 texture support');
  expect(r.enabled).toBe(true);expect(r.errors).toEqual([]);expect(r.format).toBe('rgba16unorm');
  expect(r.filteringError).toContain('UnfilterableFloat');
  expect(r.pixels).toEqual([255,128,64,255,64,128,255,255]);
});

test('RGBA16_UNORM writes retain 16-bit values and support filtered reads in the same submission', async ({page}) => {
  await page.goto('/health');
  const result = await page.evaluate(async () => {
    const { requestGameDevice } = await import('/runtime/web/gpu-device.js');
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter.features.has('texture-formats-tier1') || !adapter.features.has('float32-filterable'))
      return { supported: false };
    const device = await requestGameDevice(adapter);
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    // Adjacent red codes would collapse to one value in a half-float
    // intermediate. Green varies across the texel boundary to test filtering.
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
      return vec4(p[i],0.,1.); }`;
    const write = `@fragment fn main(@builtin(position) p:vec4<f32>) -> @location(0) vec4<f32> {
      return vec4((32768. + floor(p.x))/65535., floor(p.x), 1.2, -0.1); }`;
    const read = `@group(0) @binding(0) var image: texture_2d<f32>;
      @group(0) @binding(1) var linearSampler: sampler;
      @fragment fn main() -> @location(0) vec4<f32> {
        let a = textureLoad(image, vec2<i32>(0,0), 0);
        let b = textureLoad(image, vec2<i32>(1,0), 0);
        let mid = textureSampleLevel(image,linearSampler,vec2<f32>(0.5),0.);
        return vec4((b.r-a.r)*65535.,mid.g,mid.b,mid.a); }`;
    const replay = new NvnReplayer({
      getGpu: () => ({device,format:'rgba8unorm'}),
      getModule: () => ({HEAPU8:new Uint8Array(1024),_nx_nvn_present_storage_lo:()=>0}),
      getManifest: () => ({shaders:{}}),
      compiled: new Map([['v',{code:vs}],['w',{code:write}],['r',{code:read}]]),
      pipelines: new Map([[1,{vs:'v',ps:'w'}],[2,{vs:'v',ps:'r'}]]),
    });
    replay.textureDesc = (_, serial) => ({guest:serial*4096, width:2, height:1, levels:1,
      format:serial === 1 ? 0x2a : 0x25, target:1, depth:1, view:{}});
    const packet = {prim:4,count:3,va:[],vs:[],vb:[],ub:[],vp:[],sc:[],tex:[]};
    // Two consumers share one copy in a pass. No CPU bytes contain the
    // producer's output, so an upload from guest memory cannot pass.
    const consumer = {...packet,prog:2,rtsnap:[2],tex:[{stage:1,idx:0,handle:1,serial:1}]};
    await replay.render([{...packet,prog:1,rtsnap:[1]},consumer,consumer], [0,0,0,1]);
    const src = replay.targetTexture(device,1);
    const dst = replay.targetTexture(device,2);
    const buf = device.createBuffer({size:512,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
    const encoder = device.createCommandEncoder();
    if (src) encoder.copyTextureToBuffer({texture:src.tex},{buffer:buf,bytesPerRow:256},[2,1]);
    if (dst) encoder.copyTextureToBuffer({texture:dst.tex},{buffer:buf,offset:256,bytesPerRow:256},[1,1]);
    device.queue.submit([encoder.finish()]);
    await buf.mapAsync(GPUMapMode.READ);
    const bytes = buf.getMappedRange();
    const data = {supported:true,errors,reasons:replay.reasons,copies:replay.norm16CopyCount,
      raw:[...new Uint16Array(bytes,0,8)], pixel:[...new Uint8Array(bytes,256,4)]};
    buf.unmap();
    buf.destroy();
    device.destroy();
    return data;
  });
  test.skip(!result.supported,'requires normalized attachments and filterable float32');
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.raw).toEqual([32768,0,65535,0,32769,65535,65535,0]);
  expect(result.pixel).toEqual([255,128,255,0]);
  expect(result.copies).toBe(1);
});
