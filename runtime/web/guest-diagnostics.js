// Bounded, approximate read-only samples. Guest threads keep running; register
// and pointed-to-memory values must not be treated as a coherent checkpoint.
export function threadSnapshots(m) {
  if(typeof m?._nx_guest_thread_snapshot!=='function')return [];
  const heap=m.HEAPU8,base=m._nx_nvn_mem_addr()>>>0,size=m._nx_nvn_mem_size()>>>0;
  const hex=x=>'0x'+x.toString(16);
  const word=addr=>{
    if(addr<0n||addr>0xffffffffffffffffn)return null;
    const bytes=new Uint8Array(8);
    for(let i=0;i<8;i++){
      const a=addr+BigInt(i),off=m._nx_nvn_g2p(Number(a&0xffffffffn),Number(a>>32n))>>>0;
      if(off===0xffffffff||off>=size||base+off>=heap.length)return null;
      bytes[i]=heap[base+off];
    }
    return new DataView(bytes.buffer).getBigUint64(0,true);
  };
  const rows=[];let activeMemory=0;
  for(let slot=0;slot<512;slot++){
    const ptr=m._nx_guest_thread_snapshot(slot)>>>0;if(!ptr||ptr+39*8>heap.length)continue;
    const own=heap.slice(ptr,ptr+39*8),view=new DataView(own.buffer);
    const u=Array.from({length:39},(_,i)=>view.getBigUint64(i*8,true));
    if(u[0]!==1n||u[1]!==BigInt(slot))continue;
    const flags=Number(u[3]),regs=u.slice(8),frames=[],memory=[];
    let fp=regs[29];
    for(let i=0;i<16;i++){
      if(fp<0x1000n||fp%8n)break;
      const prev=word(fp),ret=word(fp+8n);if(prev===null||ret===null||ret<0x1000n)break;
      frames.push({fp:hex(fp),ret:hex(ret)});if(prev<=fp)break;fp=prev;
    }
    if((flags&3)===1&&!(flags&4)&&activeMemory++<8){
      for(const register of [0,19,20,21,22,23,24,25,26,27,28]){
        const address=regs[register];if(address<0x1000n)continue;
        const words=[];for(let i=0;i<16;i++){const v=word(address+BigInt(i*8));if(v===null)break;words.push(hex(v));}
        if(words.length)memory.push({register,address:hex(address),words});
      }
    }
    rows.push({slot,tid:Number(u[2]),flags,pc:hex(u[4]),sp:hex(u[5]),arg:hex(u[6]),entry:hex(u[7]),
      registers:regs.map(hex),frames,memory});
  }
  return rows;
}

// Guest VA input, including PAC/alias handling by the native nonfaulting mapper.
// Copy page by page so adjacent virtual pages need not share physical backing.
export function guestMemorySnapshot(m,off,len) {
  if(!m?._nx_nvn_g2p)return {error:'module not ready'};
  let address;try {if(typeof off==='number'&&!Number.isSafeInteger(off))throw Error();address=BigInt(off);}catch{return {error:'invalid guest address'};}
  if(address<0n||address>0xffffffffffffffffn||!Number.isInteger(len)||len<0||len>65536||address+BigInt(len)>0x10000000000000000n)
    return {error:'invalid guest range'};
  const heap=m.HEAPU8,base=m._nx_nvn_mem_addr()>>>0,size=m._nx_nvn_mem_size()>>>0,copy=new Uint8Array(len);
  for(let done=0;done<len;){
    const at=address+BigInt(done),take=Math.min(len-done,4096-Number(at&4095n));
    const physical=m._nx_nvn_g2p(Number(at&0xffffffffn),Number(at>>32n))>>>0;
    if(physical===0xffffffff||physical+take>size||base+physical+take>heap.length)return {error:'unmapped guest range',off:'0x'+at.toString(16)};
    copy.set(heap.subarray(base+physical,base+physical+take),done);done+=take;
  }
  return {off:'0x'+address.toString(16),len,hex:Array.from(copy,b=>b.toString(16).padStart(2,'0')).join(''),approximate:true};
}
