// Ryujinx's support buffer is host state, separate from guest c0/c1/c2 banks.
// The pinned native reference initializes all 73 render scales to 1. WGSL's
// scalar arrays are compact here, unlike the 16-byte MSL array elements.
export function supportBufferLayout(code, type) {
  if (!/^\w+$/.test(type)) return null;
  const body = new RegExp('struct\\s+' + type + '\\s*\\{([^}]+)\\}').exec(code)?.[1];
  if (!body) return null;
  const members = [];
  let start = 0, depth = 0;
  for (let i = 0; i <= body.length; i++) {
    if (body[i] === '<') depth++;
    if (body[i] === '>') depth--;
    if ((body[i] === ',' && depth === 0) || i === body.length) {
      const member = body.slice(start, i).trim();
      if (member) {
        const m = /^\w+\s*:\s*(.+)$/.exec(member);
        if (!m) return null; // Explicit layout attributes need a new schema.
        members.push(m[1].replace(/\s/g, ''));
      }
      start = i + 1;
    }
  }
  const schema = ['u32', 'array<u32,8>', 'vec4<f32>', 'vec4<f32>', 'i32',
                  'array<f32,73>', 'vec4<i32>', 'i32'];
  if (JSON.stringify(members) !== JSON.stringify(schema)) return null;
  // u32 at 0, u32[8] at 4, vec4 at 48/64, i32 at 80, f32[73] at 84.
  return { scaleOffset: 84, scaleStride: 4, scaleCount: 73 };
}

export function fillSupportBuffer(mapped, layout) {
  const view = new DataView(mapped);
  for (let i = 0; i < layout.scaleCount; i++)
    view.setFloat32(layout.scaleOffset + i * layout.scaleStride, 1, true);
}
