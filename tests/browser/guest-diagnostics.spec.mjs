import {test,expect} from '@playwright/test';

test('thread diagnostics copy each scratch record and safely walk aliased page boundaries',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {threadSnapshots}=await import('/runtime/web/guest-diagnostics.js');
    const heap=new Uint8Array(16384),dv=new DataView(heap.buffer),scratch=256;
    const write=(offset,value)=>dv.setBigUint64(offset,BigInt(value),true);
    // The frame record spans two guest alias pages with unrelated backing.
    write(0x1ff8,0x2008);write(0x3000,0x123456);
    write(0x3008,0x2008);write(0x3010,0x234567);
    const before=heap.slice(0x1000),calls=[];
    const m={HEAPU8:heap,_nx_nvn_mem_addr:()=>0,_nx_nvn_mem_size:()=>heap.length,
      _nx_nvn_g2p:(lo,hi)=>hi||lo<0x1000||lo>=0x3000?0xffffffff:lo>=0x2000?lo+0x1000:lo,
      _nx_guest_thread_snapshot:slot=>{
        calls.push(slot);if(slot>1)return 0;
        heap.fill(0,scratch,scratch+39*8);write(scratch,1);write(scratch+8,slot);write(scratch+16,10+slot);
        write(scratch+24,5);write(scratch+32,0x123000+slot);write(scratch+(8+29)*8,0x1ff8);
        return scratch;
      }};
    const rows=threadSnapshots(m);
    return {rows,calls:calls.length,last:calls.at(-1),untouched:before.every((v,i)=>heap[0x1000+i]===v),
      oldModule:threadSnapshots({})};
  });
  expect(r.calls).toBe(512);expect(r.last).toBe(511);expect(r.untouched).toBe(true);expect(r.oldModule).toEqual([]);
  expect(r.rows.map(x=>[x.tid,x.pc])).toEqual([[10,'0x123000'],[11,'0x123001']]);
  for(const row of r.rows){expect(row.frames).toEqual([{fp:'0x1ff8',ret:'0x123456'},{fp:'0x2008',ret:'0x234567'}]);expect(row.memory).toEqual([]);}
});
