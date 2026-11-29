import {test,expect} from '@playwright/test';

test('decoded volumes upload each mip with a single-slice image stride',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {texLayout,decodeTexture,uploadTexture}=await import('/runtime/web/nvn-texture.js');
    const device=await(await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
    const results=[];
    for(const [format,pixel] of [[0x25,[17,34,51,255]],[0x29,[0,56,0,60,0,0,0,60]]]){
      const desc={target:2,width:16,height:8,depth:4,levels:3,format,samples:1,flags:0};
      const layout=texLayout(desc),heap=new Uint8Array(layout.size);
      for(let i=0;i<heap.length;i++)heap[i]=pixel[i%pixel.length];
      const decoded=decodeTexture(desc,layout,heap,0),texture=uploadTexture(device,decoded);
      const buffer=device.createBuffer({size:768,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
      const encoder=device.createCommandEncoder();
      for(let mip=0;mip<3;mip++)encoder.copyTextureToBuffer({texture,mipLevel:mip,
        origin:[0,0,Math.max(1,desc.depth>>mip)-1]},
        {buffer,offset:mip*256,bytesPerRow:256},[1,1,1]);
      device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
      const bytes=new Uint8Array(buffer.getMappedRange());
      results.push({rows:decoded.levels.map(l=>l.rows),pixels:[0,256,512].map(i=>[...bytes.slice(i,i+pixel.length)])});
      buffer.unmap();buffer.destroy();texture.destroy();
    }
    device.destroy();return {errors,results};
  });
  expect(r.errors).toEqual([]);
  expect(r.results).toEqual([
    {rows:[8,4,2],pixels:Array(3).fill([17,34,51,255])},
    {rows:[8,4,2],pixels:Array(3).fill([0,56,0,60,0,0,0,60])},
  ]);
});
