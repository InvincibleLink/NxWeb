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


test('guest readback handles disjoint alias pages and rejects oversized or unmapped requests',async({page})=>{
  await page.goto('/health');
  const r=await page.evaluate(async()=>{
    const {guestMemorySnapshot}=await import('/runtime/web/guest-diagnostics.js');
    const HEAPU8=new Uint8Array(16384);HEAPU8.set([1,2],0x1ffe);HEAPU8.set([3,4],0x3000);
    const m={HEAPU8,_nx_nvn_mem_addr:()=>0,_nx_nvn_mem_size:()=>HEAPU8.length,
      _nx_nvn_g2p:(lo,hi)=>hi||lo<0x1000||lo>=0x3000?0xffffffff:lo>=0x2000?lo+0x1000:lo};
    const good=guestMemorySnapshot(m,0x1ffe,4);HEAPU8.fill(0);
    return {good,large:guestMemorySnapshot(m,0x1000,65537),unmapped:guestMemorySnapshot(m,0,1),
      unsafe:guestMemorySnapshot(m,Number.MAX_SAFE_INTEGER+1,1),notReady:guestMemorySnapshot(null,0,1)};
  });
  expect(r.good).toEqual({off:'0x1ffe',len:4,hex:'01020304',approximate:true});
  expect(r.large.error).toBe('invalid guest range');expect(r.unmapped.error).toBe('unmapped guest range');
  expect(r.unsafe.error).toBe('invalid guest address');expect(r.notReady.error).toBe('module not ready');
});

test('live worker responds to bounded guest readback requests without changing guest state',async({page})=>{
  await page.goto('/runtime/web/botw.html?limit=10000&exp=0');
  await page.waitForFunction(()=>window.__nxm?.entering===true);
  const r=await page.evaluate(async()=>({good:await window.__nxDump(0x1000000,16),
    invalid:await window.__nxDump(0xfffff000,8),large:await window.__nxDump(0,65537)}));
  expect(r.good.len).toBe(16);expect(r.good.hex).toMatch(/^[0-9a-f]{32}$/);expect(r.good.approximate).toBe(true);
  expect(r.invalid.error).toBe('unmapped guest range');expect(r.large.error).toBe('invalid guest range');
});
