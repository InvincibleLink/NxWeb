import {test,expect} from '@playwright/test';

test('NVN mixed MRT formats and sparse color slots retain their attachment identity',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const {requestGameDevice}=await import('/runtime/web/gpu-device.js');
    const {createPipeline}=await import('/runtime/web/gpu-shader.js');
    const device=await requestGameDevice(await navigator.gpu.requestAdapter());
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const canvas=device.createTexture({size:[2,2],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT});
    const gpu={device,format:'rgba8unorm',canvasW:2,canvasH:2,ctx:{getCurrentTexture:()=>canvas}};
    const formats=[0,0x25,0x3f,0x3f,0x3f,0x01,0x25,0x25,0,0x32];
    const vs=`@vertex fn main(@builtin(vertex_index)i:u32)->@builtin(position)vec4<f32>{
      let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));return vec4(p[i],.25,1.);}`;
    const ps=`struct Out{@location(0)a:vec4<f32>,@location(1)b:vec4<f32>,@location(2)c:vec4<f32>,
      @location(3)d:vec4<f32>,@location(4)e:vec4<f32>,@location(5)f:vec4<f32>}
      @fragment fn main()->Out{return Out(vec4(1.,0.,0.,1.),vec4(0.,1.,0.,1.),vec4(0.,0.,1.,1.),
        vec4(1.,1.,0.,1.),vec4(.5,0.,0.,1.),vec4(0.,1.,1.,1.));}`;
    const sparse=`struct Out{@location(1)a:vec4<f32>,@location(3)b:vec4<f32>}
      @fragment fn main()->Out{return Out(vec4(1.,0.,0.,1.),vec4(0.,1.,0.,1.));}`;
    const programs=new Map([[1,{vs:'v',ps:'p'}]]);
    const replay=new NvnReplayer({getGpu:()=>gpu,getModule:()=>({HEAPU8:new Uint8Array(65536)}),getManifest:()=>({shaders:{}}),
      pipelines:programs,compiled:new Map([['v',{code:vs}],['p',{code:ps}],['s',{code:sparse}]])});
    replay.textureDesc=(_handle,serial)=>({guest:4096*serial,width:2,height:2,depth:1,target:1,levels:1,
      format:formats[serial],samples:1,flags:0,view:{}});
    const read=async serial=>{
      const entry=replay.targetTexture(device,serial);
      const pipe=await createPipeline(device,{code:vs},{code:`@group(0) @binding(0)var image:texture_2d<f32>;
        @fragment fn main()->@location(0)vec4<f32>{return textureLoad(image,vec2<i32>(0),0);}`},
        {format:'rgba8unorm',vertexBuffers:[]});
      const bg=device.createBindGroup({layout:pipe.bgl,entries:[{binding:0,resource:entry.view}]});
      const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
      const buffer=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const encoder=device.createCommandEncoder(),pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.setBindGroup(0,bg);pass.draw(3);pass.end();
      encoder.copyTextureToBuffer({texture},{buffer,bytesPerRow:256},[1,1,1]);
      device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
      const pixel=[...new Uint8Array(buffer.getMappedRange(),0,4)];buffer.unmap();buffer.destroy();texture.destroy();return pixel;
    };
    const outputs=[];
    for(const slots of [[1,2,3,4,5,6,0,0],[1,7,3,4,5,6,0,0],[0,1,0,2,0,0]]){
      const sparseCase=slots[0]===0;programs.set(1,{vs:'v',ps:sparseCase?'s':'p'});
      await replay.render([{prog:1,prim:4,va:[],vs:[],vb:[],ub:[],tex:[],vp:[],sc:[],rtsnap:slots,
        depthsnap:sparseCase?0:9,count:3,instances:1}],[0,0,0,1]);
      const pixels=[];for(const serial of slots.filter(x=>x))pixels.push(await read(serial));outputs.push(pixels);
    }
    const result={errors,outputs,draws:replay.draws,cacheEntries:replay.pipeCache.size,reasons:replay.reasons,
      mixed:replay.mixedTargetPipelines};
    for(const e of replay.store.values())e.tex.destroy();canvas.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);
  const mixed=[[255,0,0,255],[0,255,0,255],[0,0,255,255],[255,255,0,255],[128,0,0,255],[0,255,255,255]];
  expect(r.outputs).toEqual([mixed,mixed,[[255,0,0,255],[0,255,0,255]]]);
  expect(r.draws).toBe(3);expect(r.cacheEntries).toBe(3);expect(r.reasons).toEqual({});expect(r.mixed).toBe(3);
});
