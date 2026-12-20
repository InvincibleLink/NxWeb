// Byte-exact source streams stay intact; unsupported packed attributes are
// expanded into appended float fields in a separate GPU representation.
export function vertexFormatBytes(format) {
  const m=/^(?:float|uint|sint)(16|32)(?:x([234]))?$/.exec(format);
  return m?Number(m[1])/8*Number(m[2]||1):0;
}

export function vertexRequiredBytes(packet,plan,indices) {
  let vertices=Math.max(1,packet.instances>>>0);
  if(plan.stepMode!=='instance') {
    const count=packet.count>>>0;
    vertices=(packet.first>>>0)+Math.max(1,count);
    if(packet.indexed) {
      const bytes=[1,2,4][packet.itype];
      if(!bytes||!indices||indices.byteLength<count*bytes)throw new Error('invalid packed vertex index range');
      const view=new DataView(indices.buffer,indices.byteOffset,count*bytes);vertices=1;
      const base=packet.first>>>0;
      for(let i=0;i<count;i++) {
        const index=bytes===1?view.getUint8(i):bytes===2?view.getUint16(i*2,true):view.getUint32(i*4,true);
        vertices=Math.max(vertices,base+index+1);
      }
    }
  }
  const bytes=(vertices-1)*plan.sourceStride+plan.sourceNeed;
  if(!Number.isSafeInteger(bytes))throw new Error('invalid packed vertex source size');
  return bytes;
}

export function repackVertexStream(source,plan,maxBytes=0x10000000) {
  const {sourceStride,sourceNeed,arrayStride,conversions}=plan;
  if(!Number.isInteger(sourceStride)||!Number.isInteger(sourceNeed)||!Number.isInteger(arrayStride)||sourceStride<=0||sourceNeed>sourceStride||sourceNeed<=0||arrayStride<sourceStride)
    throw new Error('invalid packed vertex stream layout');
  for(const c of conversions) {
    if(c.kind!=='snorm1010102'&&c.kind!=='copy')throw new Error('invalid packed vertex attribute');
    if(!Number.isInteger(c.offset)||!Number.isInteger(c.outputOffset)||c.offset<0||c.outputOffset<sourceStride)
      throw new Error('invalid packed vertex attribute');
    if(c.kind==='snorm1010102') {
      if(c.offset+4>sourceNeed||c.outputOffset+16>arrayStride)throw new Error('invalid packed vertex attribute');
    } else {
      const nb=c.bytes|0;
      /* Byte-exact relocation for attributes NVN packed at a non-4-aligned
         offset (WebGPU requires 4-byte alignment). */
      if(!Number.isInteger(c.bytes)||nb<=0||c.offset+nb>sourceNeed||c.outputOffset+(Math.ceil(nb/4)*4)>arrayStride)
        throw new Error('invalid packed vertex attribute');
    }
  }
  const count=source.length<sourceNeed?0:Math.floor((source.length-sourceNeed)/sourceStride)+1;
  if(!count||!Number.isSafeInteger(count*arrayStride)||count*arrayStride>maxBytes)
    throw new Error('packed vertex buffer exceeds available range');
  const output=new Uint8Array(count*arrayStride);
  const input=new DataView(source.buffer,source.byteOffset,source.byteLength),out=new DataView(output.buffer);
  for(let i=0;i<count;i++) {
    const from=i*sourceStride,to=i*arrayStride;
    output.set(source.subarray(from,Math.min(from+sourceStride,source.length)),to);
    for(const c of conversions) {
      if(c.kind==='copy') {
        output.set(source.subarray(from+c.offset,from+c.offset+c.bytes),to+c.outputOffset);
        continue;
      }
      const packed=input.getUint32(from+c.offset,true);
      const values=[(packed<<22)>>22,(packed<<12)>>22,(packed<<2)>>22,packed>>30];
      values.forEach((v,k)=>out.setFloat32(to+c.outputOffset+k*4,Math.max(-1,v/(k===3?1:511)),true));
    }
  }
  return output;
}
