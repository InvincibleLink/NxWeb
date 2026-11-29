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
