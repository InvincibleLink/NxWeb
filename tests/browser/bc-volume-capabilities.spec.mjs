import {test,expect} from '@playwright/test';

// Original synthetic blocks only. Prove byte-preserving render/copy feasibility
// before introducing a compressed render-target representation in replay.
test('BC volume slices preserve raw integer blocks through a render shadow, including the last mip',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const adapter=await navigator.gpu.requestAdapter();
    const features=[...adapter.features];
    if(!features.includes('texture-compression-bc-sliced-3d'))return {supported:false,features};
    // Exercise the same feature negotiation as the game worker.
    const {requestGameDevice}=await import('/runtime/web/gpu-device.js');
    const device=await requestGameDevice(adapter);
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const bc=device.createTexture({size:[32,32,32],dimension:'3d',mipLevelCount:6,format:'bc4-r-unorm',
      usage:GPUTextureUsage.COPY_DST|GPUTextureUsage.COPY_SRC|GPUTextureUsage.TEXTURE_BINDING});
    const vertex=device.createShaderModule({code:`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4f{
      let p=array<vec2f,3>(vec2f(-1.,-1.),vec2f(3.,-1.),vec2f(-1.,3.));return vec4f(p[i],0.,1.);}`});
    const uint=device.createRenderPipeline({layout:'auto',vertex:{module:vertex,entryPoint:'main'},
      fragment:{module:device.createShaderModule({code:`@fragment fn main()->@location(0)vec4u{return vec4u(32896u,0u,0u,0u);}`}),
        entryPoint:'main',targets:[{format:'rgba16uint'}]}});
    const enc=device.createCommandEncoder(),resources=[];
    for(const [mip,z,width] of [[0,3,32],[5,0,1]]){
      const n=Math.ceil(width/4),physical=Math.max(4,width),bytes=new Uint8Array(256*n);
      for(let y=0;y<n;y++)for(let x=0;x<n;x++){bytes[y*256+x*8]=64;bytes[y*256+x*8+1]=64;}
      device.queue.writeTexture({texture:bc,mipLevel:mip,origin:[0,0,z]},bytes,{bytesPerRow:256,rowsPerImage:n},[physical,physical,1]);
      const shadow=device.createTexture({size:[n,n],format:'rgba16uint',usage:
        GPUTextureUsage.COPY_DST|GPUTextureUsage.COPY_SRC|GPUTextureUsage.RENDER_ATTACHMENT});
      const staging=device.createBuffer({size:256*n,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.COPY_SRC});
      resources.push(shadow,staging);
      enc.copyTextureToBuffer({texture:bc,mipLevel:mip,origin:[0,0,z]},
        {buffer:staging,bytesPerRow:256,rowsPerImage:n},[physical,physical,1]);
      enc.copyBufferToTexture({buffer:staging,bytesPerRow:256,rowsPerImage:n},{texture:shadow},[n,n,1]);
      const pass=enc.beginRenderPass({colorAttachments:[{view:shadow.createView(),loadOp:'load',storeOp:'store'}]});
      pass.setPipeline(uint);pass.setScissorRect(n>1?1:0,n>1?1:0,1,1);pass.draw(3);pass.end();
      enc.copyTextureToBuffer({texture:shadow},{buffer:staging,bytesPerRow:256,rowsPerImage:n},[n,n,1]);
      enc.copyBufferToTexture({buffer:staging,bytesPerRow:256,rowsPerImage:n},
        {texture:bc,mipLevel:mip,origin:[0,0,z]},[physical,physical,1]);
    }
    const sample=device.createRenderPipeline({layout:'auto',vertex:{module:vertex,entryPoint:'main'},
      fragment:{module:device.createShaderModule({code:`@group(0) @binding(0)var image:texture_3d<f32>;
        @fragment fn main(@builtin(position)p:vec4f)->@location(0)vec4f{
          switch u32(p.x){case 0u:{return textureLoad(image,vec3i(0,0,3),0);}
          case 1u:{return textureLoad(image,vec3i(4,4,3),0);}
          case 2u:{return textureLoad(image,vec3i(0,0,2),0);}
          default:{return textureLoad(image,vec3i(0),5);}}}`}),entryPoint:'main',targets:[{format:'rgba8unorm'}]}});
    const target=device.createTexture({size:[4,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const pass=enc.beginRenderPass({colorAttachments:[{view:target.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(sample);pass.setBindGroup(0,device.createBindGroup({layout:sample.getBindGroupLayout(0),
      entries:[{binding:0,resource:bc.createView()}]}));pass.draw(3);pass.end();
    const read=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    enc.copyTextureToBuffer({texture:target},{buffer:read,bytesPerRow:256},[4,1,1]);
    device.queue.submit([enc.finish()]);await read.mapAsync(GPUMapMode.READ);
    const pixels=[...new Uint8Array(read.getMappedRange(),0,16)];
    read.unmap();for(const resource of [read,target,bc,...resources])resource.destroy();device.destroy();
    return {supported:true,features,errors,pixels};
  });
  console.log('BC volume capability',JSON.stringify(r));
  test.skip(!r.supported,'adapter does not advertise sliced BC volumes');
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([64,0,0,255,128,0,0,255,0,0,0,255,128,0,0,255]);
});

test('replay updates BC4 volume blocks through integer views without clearing adjacent slices', async ({page}) => {
  await page.goto('/health');
  const result = await page.evaluate(async () => {
    const {NvnReplayer} = await import('/runtime/web/nvn-replay.js');
    const {requestGameDevice} = await import('/runtime/web/gpu-device.js');
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter.features.has('texture-compression-bc-sliced-3d')) return null;
    const device = await requestGameDevice(adapter);
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    // The fragment result carries four integer words in floating registers.
    // Include a nonzero pattern in every lane to catch numeric conversion.
    const vs = `@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2f,3>(vec2f(-1.,-1.),vec2f(3.,-1.),vec2f(-1.,3.));return vec4f(p[i],0.,1.);}`;
    const ps = `@fragment fn main() -> @location(0) vec4<f32> {
      let packed = bitcast<vec4<f32>>(vec4<u32>(32896u, 1234u, 65535u, 32767u));
      return packed;
    }`;
    const replay = new NvnReplayer({
      getGpu: () => ({device,format:'rgba8unorm'}),
      getModule: () => ({HEAPU8:new Uint8Array(65536),_nx_nvn_present_storage_lo:()=>0}),
      getManifest: () => ({shaders:{}}),
      compiled: new Map([['v',{code:vs}],['p',{code:ps}]]),
      pipelines: new Map([[1,{vs:'v',ps:'p'}]]),
    });
    const desc = {guest:4096,host:4096,width:32,height:32,depth:32,levels:6,target:2,
      samples:0,format:0x49,flags:0,view:{}};
    // The render view selects one slice and mip. A plain BC4 descriptor
    // must remain a sampled resource, never a color attachment.
    replay.textureDesc = (_,serial) => serial === 0 ? desc : {...desc,view:{
      format:0x2c,levels:1,layers:1,baseLevel:serial===1?0:5,minLayer:serial===1?3:0}};
    const volume = replay.textureFor(device,0,0,'3d').tex;
    const data = new Uint8Array(8*256).fill(64);
    device.queue.writeTexture({texture:volume,origin:[0,0,3]},data,{bytesPerRow:256},[32,32,1]);
    const packet = {prog:1,prim:4,count:3,va:[],vs:[],vb:[],ub:[],tex:[],vp:[],sc:[1,1,1,1]};
    await replay.render([{...packet,rtsnap:[1]},{...packet,rtsnap:[2],sc:[0,0,1,1]}],[0,0,0,1]);
    // Read the compressed allocation itself. Each 4x4 copy returns a single
    // physical block, including for the last logical 1x1 mip.
    const buffer = device.createBuffer({size:1024,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const enc = device.createCommandEncoder();
    for (const [i,[mip,x,y,z]] of [[0,0,0,3],[0,4,4,3],[0,4,4,2],[5,0,0,0]].entries())
      enc.copyTextureToBuffer({texture:volume,mipLevel:mip,origin:[x,y,z]},
        {buffer,offset:i*256,bytesPerRow:256},[4,4,1]);
    device.queue.submit([enc.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const bytes = buffer.getMappedRange();
    const words = [0,1,2,3].map(i => [...new Uint16Array(bytes,i*256,4)]);
    buffer.unmap(); buffer.destroy(); device.destroy();
    return {errors,words,draws:replay.draws,reasons:replay.reasons,blocks:replay.bc4Writes};
  });
  test.skip(!result,'adapter does not support BC volumes');
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.draws).toBe(2);
  expect(result.blocks).toBe(2);
  const written = [32896,1234,65535,32767];
  expect(result.words).toEqual([Array(4).fill(0x4040), written, [0,0,0,0], written]);
});
