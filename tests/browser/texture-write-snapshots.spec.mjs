import { test, expect } from '@playwright/test';

test('deferred texel writes keep their array, mip, layer and padded image stride', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const heap = new Uint8Array(16384), desc = new Uint32Array(heap.buffer,256,24);
    const record = new Uint32Array(heap.buffer,512,18);
    record[0]=1; record[1]=128; record[2]=1; record[3]=1;
    record[8]=record[9]=record[10]=2; record[11]=7;
    record[12]=4096; record[14]=12; record[16]=35;
    heap.fill(0xdd,4096,4168);
    for(let z=0;z<2;z++) for(let y=0;y<2;y++) for(let x=0;x<2;x++)
      heap.set([10+x,20+y,30+z*30,255],4096+z*35+y*12+x*4);
    let live=0, snapshots=0;
    const module={HEAPU8:heap,_nx_nvn_tex_write_addr:()=>512,_nx_nvn_tex_write_count:()=>1,
      _nx_nvn_tex_write_size:()=>72,_nx_nvn_tex_write_cap:()=>1,_nx_nvn_tex_write_version:()=>2,
      _nx_nvn_tex_scratch:()=>256,_nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:(lo)=>lo,
      _nx_nvn_tex_ptr_desc:()=>{live++;desc.fill(0);desc[0]=8192;desc[4]=0x25;
        desc[5]=1;desc[6]=desc[7]=128;desc[8]=desc[9]=1;return 1;},
      _nx_nvn_tex_snap:(serial)=>{if(serial!==7)return 0;snapshots++;desc.fill(0);
        desc[0]=8192;desc[4]=0x25;desc[5]=4;desc[6]=desc[7]=desc[8]=4;desc[9]=3;return 1;}};
    const replay=new NvnReplayer({getModule:()=>module});
    const decoy=replay.ensureStoreTexture(device,{storage:8192,guest:8192,width:4,height:4,depth:1,
      target:1,levels:3,format:0x25,wgsl:'rgba8unorm'});
    record[0]=0;replay.drainWrites(device);
    const held={seen:replay.writesSeen,live,snapshots};
    record[0]=1;
    replay.drainWrites(device);
    const entry=[...replay.store.values()].find((e)=>e.tex.depthOrArrayLayers===4);
    const buffer=device.createBuffer({size:1024,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=device.createCommandEncoder();
    encoder.copyTextureToBuffer({texture:entry.tex,mipLevel:1,origin:[0,0,1]},
      {buffer,bytesPerRow:256,rowsPerImage:2},[2,2,2]);
    device.queue.submit([encoder.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const bytes=new Uint8Array(buffer.getMappedRange());
    const pixels=[...bytes.slice(0,4),...bytes.slice(512+256+4,512+256+8)];
    const result={errors,pixels,live,snapshots,held,stores:replay.store.size,
      writes:replay.writesApplied,depth:entry.tex.depthOrArrayLayers};
    buffer.unmap();buffer.destroy();entry.tex.destroy();decoy.tex.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.live).toBe(0);expect(r.snapshots).toBe(1);
  expect(r.held).toEqual({seen:0,live:0,snapshots:0});
  expect(r.stores).toBe(2);
  expect(r.depth).toBe(4);expect(r.writes).toBe(1);
  expect(r.pixels).toEqual([10,20,30,255,11,21,60,255]);
});

test('BC3 array writes use block rows and preserve padded image boundaries', async ({page}) => {
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const adapter=await navigator.gpu.requestAdapter();
    if(!adapter.features.has('texture-compression-bc'))return {unsupported:true};
    const device=await adapter.requestDevice({requiredFeatures:['texture-compression-bc']});
    const errors=[];device.addEventListener('uncapturederror',(e)=>errors.push(e.error.message));
    const heap=new Uint8Array(16384),desc=new Uint32Array(heap.buffer,256,24);
    desc[0]=8192;desc[4]=0x44;desc[5]=4;desc[6]=desc[7]=8;desc[8]=2;desc[9]=1;
    const record=new Uint32Array(heap.buffer,512,18);
    record[0]=1;record[1]=128;record[8]=record[9]=8;record[10]=2;record[11]=7;
    record[12]=4096;record[14]=48;record[16]=113;
    for(let z=0;z<2;z++)for(let row=0;row<2;row++)
      heap.fill(10+z*40+row*10,4096+z*113+row*48,4096+z*113+row*48+32);
    const module={HEAPU8:heap,_nx_nvn_tex_write_addr:()=>512,_nx_nvn_tex_write_count:()=>1,
      _nx_nvn_tex_write_size:()=>72,_nx_nvn_tex_write_cap:()=>1,_nx_nvn_tex_write_version:()=>2,
      _nx_nvn_tex_scratch:()=>256,_nx_nvn_tex_snap:()=>1,_nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:(lo)=>lo};
    const replay=new NvnReplayer({getModule:()=>module});replay.drainWrites(device);
    const entry=[...replay.store.values()][0];
    const buffer=device.createBuffer({size:1024,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const enc=device.createCommandEncoder();
    enc.copyTextureToBuffer({texture:entry.tex},{buffer,bytesPerRow:256,rowsPerImage:2},[8,8,2]);
    device.queue.submit([enc.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const data=new Uint8Array(buffer.getMappedRange());
    const result={errors,first:[data[0],data[256],data[512],data[768]],writes:replay.writesApplied};
    buffer.unmap();buffer.destroy();entry.tex.destroy();device.destroy();return result;
  });
  test.skip(r.unsupported,'adapter lacks BC texture support');
  expect(r.errors).toEqual([]);expect(r.first).toEqual([10,20,50,60]);expect(r.writes).toBe(1);
});

test('NVN 1D arrays preserve height as layers in a one-row WebGPU array', async ({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {NvnReplayer}=await import('/runtime/web/nvn-replay.js');
    const device=await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors=[];device.addEventListener('uncapturederror',(e)=>errors.push(e.error.message));
    const heap=new Uint8Array(16384),desc=new Uint32Array(heap.buffer,256,24);
    desc[0]=8192;desc[4]=0x25;desc[5]=3;desc[6]=4;desc[7]=3;desc[8]=desc[9]=1;
    const record=new Uint32Array(heap.buffer,512,18);
    record[0]=1;record[1]=128;record[8]=4;record[9]=1;record[10]=3;record[11]=7;record[12]=4096;
    for(let layer=0;layer<3;layer++)for(let x=0;x<4;x++)
      heap.set([10+x,20,30+layer*30,255],4096+layer*16+x*4);
    const module={HEAPU8:heap,_nx_nvn_tex_write_addr:()=>512,_nx_nvn_tex_write_count:()=>1,
      _nx_nvn_tex_write_size:()=>72,_nx_nvn_tex_write_cap:()=>1,_nx_nvn_tex_write_version:()=>2,
      _nx_nvn_tex_scratch:()=>256,_nx_nvn_tex_snap:()=>1,_nx_nvn_mem_addr:()=>0,_nx_nvn_g2p:(lo)=>lo};
    const replay=new NvnReplayer({getModule:()=>module});replay.drainWrites(device);
    const entry=[...replay.store.values()][0];
    const buffer=device.createBuffer({size:768,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const enc=device.createCommandEncoder();
    enc.copyTextureToBuffer({texture:entry.tex},{buffer,bytesPerRow:256,rowsPerImage:1},[4,1,3]);
    device.queue.submit([enc.finish()]);await buffer.mapAsync(GPUMapMode.READ);
    const data=new Uint8Array(buffer.getMappedRange());
    const result={errors,shape:[entry.tex.width,entry.tex.height,entry.tex.depthOrArrayLayers],
      blue:[data[2],data[258],data[514]],reasons:replay.reasons};
    buffer.unmap();buffer.destroy();entry.tex.destroy();device.destroy();return result;
  });
  expect(r.errors).toEqual([]);expect(r.reasons).toEqual({});expect(r.shape).toEqual([4,1,3]);
  expect(r.blue).toEqual([30,60,90]);
});
