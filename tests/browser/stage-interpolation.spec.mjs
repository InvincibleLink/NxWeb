import {test,expect} from '@playwright/test';

test('stage linking preserves fragment linear, centroid and default perspective interpolation',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const programs=new Map(),compiled=new Map();let index=0;
    const replay=new NvnReplayer({getGpu:()=>({device,format:'rgba8unorm'}),pipelines:programs,compiled});
    const render=async(vq,pq,asStruct)=>{
      const vs=`struct Out{@builtin(position)pos:vec4<f32>,@location(0) ${vq} value:f32}
        @vertex fn main(@builtin(vertex_index)i:u32)->Out{
          let p=array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
          let w=select(1.,2.,i==1u);return Out(vec4(p[i]*w,0.,w),select(0.,1.,i==1u));}`;
      const ps=asStruct?`struct In{@location(0) ${pq} value:f32}
        @fragment fn main(input:In)->@location(0)vec4<f32>{return vec4(input.value,0.,0.,1.);}`:
        `@fragment fn main(@location(0) ${pq} value:f32)->@location(0)vec4<f32>{return vec4(value,0.,0.,1.);}`;
      const vk='v'+index,pk='p'+index++;compiled.set(vk,{code:vs});compiled.set(pk,{code:ps});
      programs.set(1,{vs:vk,ps:pk});
      const pipe=await replay.pipelineFor({prog:1,prim:4,va:[],vs:[]},{left:1});
      if(!pipe)throw new Error(replay.pipelineErrors.join('\n'));
      const texture=device.createTexture({size:[1,1],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
      const readback=device.createBuffer({size:256,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const encoder=device.createCommandEncoder();
      const pass=encoder.beginRenderPass({colorAttachments:[{view:texture.createView(),loadOp:'clear',storeOp:'store'}]});
      pass.setPipeline(pipe.pipeline);pass.draw(3);pass.end();
      encoder.copyTextureToBuffer({texture},{buffer:readback,bytesPerRow:256},[1,1,1]);
      device.queue.submit([encoder.finish()]);await readback.mapAsync(GPUMapMode.READ);
      const pixel=new Uint8Array(readback.getMappedRange())[0];readback.unmap();readback.destroy();texture.destroy();return pixel;
    };
    const pixels=[await render('','@interpolate(linear)',false),
      await render('@interpolate(linear)','',false),
      await render('@interpolate(flat)','@interpolate(linear,centroid)',true)];
    const cacheEntries=replay.pipeCache.size,links=replay.interpolationLinks;device.destroy();return {errors,pixels,cacheEntries,links};
  });
  expect(r.errors).toEqual([]);expect(r.pixels).toEqual([64,36,64]);expect(r.cacheEntries).toBe(3);expect(r.links).toBe(3);
});

test('interpolation adaptation keeps comments, integer qualifiers and invalid interfaces explicit',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {linkVertexInterpolation}=await import('/runtime/web/gpu-stage-io.js');
    const vs=`/* 🧪 @vertex fn main() -> Fake { /* nested */ } */
      struct Other{@location(0) @interpolate(flat) x:f32}
      struct Out{@builtin(position)pos:vec4<f32>,
        @location(0) /* keep @interpolate(flat) */ @interpolate(perspective) value:f32,
        @location(3) @interpolate(flat) tag:u32}
      @vertex fn main()->Out{return Out(vec4(0.,0.,0.,1.),.25,1u);}`;
    const fragment=qualifier=>`@fragment fn main(@location(3) @interpolate(flat) tag:u32,
      @location(0) ${qualifier} value:f32)->@location(0)vec4<f32>{return vec4(value);}`;
    const linked=linkVertexInterpolation(vs,fragment('@interpolate(linear,centroid)'));
    const invalid=[
      fragment('').replace('value:f32','value:vec2<f32>'),
      fragment('').replace('@location(0)','@location(2)'),
      fragment('').replace('@location(3)','@location(0)'),
      '@fragment fn main(input:Unknown)->@location(0)vec4<f32>{return vec4(1.);}',
    ];
    return {comments:linked.includes('/* keep @interpolate(flat) */')&&linked.includes('/* 🧪'),
      other:linked.includes('struct Other{@location(0) @interpolate(flat) x:f32}'),
      integer:linked.includes('@location(3) @interpolate(flat) tag:u32'),
      linear:linked.includes('@interpolate(linear,centroid) value:f32'),
      operations:linked.slice(linked.indexOf('@vertex fn main()->Out'))===vs.slice(vs.indexOf('@vertex fn main()->Out')),
      unchanged:invalid.map(ps=>linkVertexInterpolation(vs,ps)===vs)};
  });
  expect(r).toEqual({comments:true,other:true,integer:true,linear:true,operations:true,unchanged:[true,true,true,true]});
});
