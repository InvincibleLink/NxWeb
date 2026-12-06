import {test,expect} from '@playwright/test';

test('fallback texture views keep color, depth and array types separate',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const replay=new NvnReplayer({});
    const color=replay.dummyTexture(device,'texture_2d<f32>');
    const depth=replay.dummyTexture(device,'texture_depth_2d_array');
    const array=replay.dummyTexture(device,'texture_2d_array<f32>');
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`@group(0) @binding(0)var color:texture_2d<f32>;
      @group(0) @binding(1)var depth:texture_depth_2d_array;
      @group(0) @binding(2)var layers:texture_2d_array<f32>;
      @fragment fn main()->@location(0)vec4<f32>{return vec4(
        textureLoad(color,vec2<i32>(0),0).r,textureLoad(depth,vec2<i32>(0),0,0),
        textureLoad(layers,vec2<i32>(0),0,0).b,1.);}`;
    const pipe=await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]});
    const bg=device.createBindGroup({layout:pipe.bgl,entries:[color,depth,array].map((t,binding)=>({binding,resource:t.view}))});
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder(),pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={errors,pixel:[...new Uint8Array(buffer.getMappedRange(),0,4)],
      distinct:color!==depth&&depth!==array&&color!==array,reused:replay.dummyTexture(device,'texture_depth_2d_array')===depth};
    buffer.unmap();buffer.destroy();texture.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([255,0,255,255]);
  expect(r.distinct).toBe(true);expect(r.reused).toBe(true);
});

test('cube defaults cover every face and integer defaults have matching sample types',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const replay=new NvnReplayer({});
    const cube=replay.dummyTexture(device,'texture_cube<f32>'),cubes=replay.dummyTexture(device,'texture_cube_array<f32>');
    const unsigned=replay.dummyTexture(device,'texture_2d< u32 >'),signed=replay.dummyTexture(device,'texture_2d<i32>');
    const sampler=device.createSampler();
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],0.,1.);}`;
    const ps=`@group(0) @binding(0)var image:texture_cube<f32>;
      @group(0) @binding(1)var images:texture_cube_array<f32>;
      @group(0) @binding(2)var unsigned:texture_2d<u32>;
      @group(0) @binding(3)var signed:texture_2d<i32>;
      @group(0) @binding(4)var smp:sampler;
      @fragment fn main()->@location(0)vec4<f32>{
        let directions=array<vec3<f32>,6>(vec3(1.,0.,0.),vec3(-1.,0.,0.),vec3(0.,1.,0.),vec3(0.,-1.,0.),vec3(0.,0.,1.),vec3(0.,0.,-1.));
        var sum=vec2<f32>(0.);for(var i=0u;i<6u;i++){
          sum+=vec2(textureSampleLevel(image,smp,directions[i],0.).r,textureSampleLevel(images,smp,directions[i],0,0.).g);}
        return vec4(sum/6.,f32(textureLoad(unsigned,vec2<i32>(0),0).r),f32(textureLoad(signed,vec2<i32>(0),0).r));}`;
    const pipe=await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]});
    const bg=device.createBindGroup({layout:pipe.bgl,entries:[cube.view,cubes.view,unsigned.view,signed.view,sampler].map((resource,binding)=>({resource,binding}))});
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder(),pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={errors,pixel:[...new Uint8Array(buffer.getMappedRange(),0,4)],
      reused:replay.dummyTexture(device,'texture_2d<u32>')===unsigned,distinct:unsigned!==signed};
    buffer.unmap();buffer.destroy();texture.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([255,255,255,255]);
  expect(r.reused).toBe(true);expect(r.distinct).toBe(true);
});

test('NVN depth-only packets write depth without acquiring a canvas image',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const canvas=device.createTexture({size:[2,2],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT});
    let acquired=0;const gpu={device,format:'rgba8unorm',canvasW:2,canvasH:2,ctx:{getCurrentTexture:()=>{acquired++;return canvas;}}};
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],.25,1.);}`;
    const replay=new NvnReplayer({getGpu:()=>gpu,getModule:()=>({HEAPU8:new Uint8Array(1024)}),getManifest:()=>({shaders:{}}),
      pipelines:new Map([[1,{vs:'v',ps:'p'}]]),compiled:new Map([['v',{code:vs}],['p',{code:'@fragment fn main(){}'}]])});
    replay.textureDesc=()=>({guest:4096,width:2,height:2,depth:1,target:1,levels:1,format:0x32,samples:1,view:{}});
    await replay.render([{prog:1,prim:4,va:[],vs:[],vb:[],ub:[],tex:[],vp:[],sc:[],rtsnap:[],depthsnap:1,count:3,instances:1}],[0,0,1,1]);
    const depth=replay.depthTexture(device,1,1);
    const ps=`@group(0) @binding(0)var image:texture_depth_2d;
      @fragment fn main()->@location(0)vec4<f32>{return vec4(textureLoad(image,vec2<i32>(0),0),0.,0.,1.);}`;
    const pipe=await createPipeline(device,{code:vs},{code:ps},{format:'rgba8unorm',vertexBuffers:[]});
    const bg=device.createBindGroup({layout:pipe.bgl,entries:[{binding:0,resource:depth.view}]});
    const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
    const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder(),pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
    pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
    encoder.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1,1]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const result={errors,pixel:[...new Uint8Array(buffer.getMappedRange(),0,4)],acquired,draws:replay.draws,reasons:replay.reasons};
    buffer.unmap();buffer.destroy();texture.destroy();canvas.destroy();depth.tex.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.pixel).toEqual([64,0,0,255]);
  expect(r.acquired).toBe(0);expect(r.draws).toBe(1);expect(r.reasons).toEqual({});
});
