// Shared shader/pipeline helpers for the WebGPU path.
//
// The offline translation normalizes every resource of one shader module to
// @group(0) with dense bindings. WebGPU keys bindings per group, not per stage,
// so when a vertex and a fragment module are linked into one pipeline their
// binding numbers must not collide. The vertex module keeps its numbering; the
// fragment module is shifted past the vertex module's last binding.

const BIND_DECL = /@group\((\d+)\)\s*@binding\((\d+)\)\s*var(?:<([^>]*)>)?\s+(\w+)\s*:\s*([A-Za-z0-9_<>,\s]+);/g;

/** Map binding -> { space, wgslType, access, name } for one module. */
export function parseBindings(code) {
  const out = new Map();
  let m;
  BIND_DECL.lastIndex = 0;
  while ((m = BIND_DECL.exec(code)) !== null) {
    const binding = Number(m[2]);
    const attr = (m[3] || '').trim();
    const name = m[4];
    const type = m[5].trim();
    let space = 'texture', access = '';
    if (attr.startsWith('uniform')) space = 'uniform';
    else if (attr.startsWith('storage')) {
      space = 'storage';
      access = attr.includes('read_write') ? 'read_write' : 'read';
    } else if (/^sampler/.test(type)) space = 'sampler';
    else if (/^texture_storage/.test(type)) space = 'storageTexture';
    out.set(binding, { binding, space, access, name, wgslType: type });
  }
  return out;
}

function viewDimension(type) {
  if (/^texture_1d/.test(type)) return '1d';
  if (/^texture_2d_array/.test(type) || /^texture_depth_2d_array/.test(type)) return '2d-array';
  if (/^texture_3d/.test(type)) return '3d';
  if (/^texture_cube_array/.test(type) || /^texture_depth_cube_array/.test(type)) return 'cube-array';
  if (/^texture_cube/.test(type) || /^texture_depth_cube/.test(type)) return 'cube';
  return '2d';
}

function sampleType(type) {
  if (/^texture_depth/.test(type)) return 'depth';
  if (/<(u32|i32)>/.test(type)) return /u32/.test(type) ? 'uint' : 'sint';
  if (/<f32>/.test(type)) return 'float';
  return 'float';
}

/** WebGPU bind group layout entries for one module's parsed bindings. */
export function layoutEntries(bindings, visibility) {
  const entries = [];
  for (const b of bindings.values()) {
    const entry = { binding: b.binding, visibility };
    if (b.space === 'uniform') entry.buffer = { type: 'uniform' };
    else if (b.space === 'storage') entry.buffer = { type: b.access === 'read_write' ? 'storage' : 'read-only-storage' };
    else if (b.space === 'sampler')
      entry.sampler = { type: /comparison/.test(b.wgslType) ? 'comparison' : 'filtering' };
    else if (b.space === 'storageTexture') {
      const fm = /^texture_storage_[0-9a-z]+<([^,]+),/.exec(b.wgslType);
      entry.storageTexture = {
        access: /read_write/.test(b.wgslType) ? 'read-write' : 'write-only',
        format: fm ? fm[1].trim() : 'rgba8unorm',
        viewDimension: viewDimension(b.wgslType.replace('texture_storage', 'texture')),
      };
    } else {
      entry.texture = {
        sampleType: sampleType(b.wgslType),
        viewDimension: viewDimension(b.wgslType),
        multisampled: false,
      };
    }
    entries.push(entry);
  }
  return entries;
}

function vertexFormat(type) {
  const t = type.trim();
  const v = /^vec([234])<([fui])(16|32)>$/.exec(t);
  if (v) {
    const n = Number(v[1]);
    const scalar = v[2] === 'f' ? 'float' : v[2] === 'u' ? 'uint' : 'sint';
    return `${scalar}${v[3]}x${n}`;
  }
  const s = /^([fui])(16|32)$/.exec(t);
  if (s) return (s[1] === 'f' ? 'float' : s[1] === 'u' ? 'uint' : 'sint') + s[2];
  return null;
}

const LOC_PARAM = /@location\((\d+)\)\s*\w+\s*:\s*([A-Za-z0-9_<>]+)/g;

/** Vertex buffer layouts (one tightly packed stream per shader location). */
export function parseVertexLayout(code) {
  const at = code.indexOf('@vertex');
  if (at < 0) return null;
  const open = code.indexOf('fn ', at);
  if (open < 0) return null;
  const paren = code.indexOf('(', open);
  const close = code.indexOf(')', paren);
  if (paren < 0 || close < 0) return null;
  const sig = code.slice(paren + 1, close);
  const attrs = [];
  let offset = 0;
  LOC_PARAM.lastIndex = 0;
  let m;
  while ((m = LOC_PARAM.exec(sig)) !== null) {
    const format = vertexFormat(m[2]);
    if (!format) continue;
    const size = /x([234])$/.exec(format);
    const bytes = (format.startsWith('float') || format.startsWith('sint') || format.startsWith('uint') ? 4 : 2) *
                  (size ? Number(size[1]) : 1);
    attrs.push({ shaderLocation: Number(m[1]), offset, format, size: bytes });
    offset += bytes;
  }
  attrs.sort((a, b) => a.shaderLocation - b.shaderLocation);
  const stride = Math.max(4, offset);
  return {
    stride,
    attributes: attrs.map((a) => ({ shaderLocation: a.shaderLocation, offset: a.offset, format: a.format })),
  };
}

/** Shift every @group(g) @binding(b) declaration of a module by `offset`. */
export function shiftBindings(code, offset) {
  if (!offset) return code;
  return code.replace(BIND_DECL, (all, group, binding, attr, name, type) => {
    const b = Number(binding) + offset;
    const a = attr === undefined ? '' : `<${attr}>`;
    return `@group(${group}) @binding(${b}) var${a} ${name}: ${type};`;
  });
}

export function maxBinding(bindings) {
  let max = -1;
  for (const b of bindings.keys()) if (b > max) max = b;
  return max;
}

/**
 * Create one render pipeline from a translated VS/PS pair.
 * `state` carries the NVN draw state captured later; defaults are the common
 * case (triangle list, opaque, no depth, tightly packed vertex stream).
 */
export async function createPipeline(device, vs, ps, state = {}) {
  const format = state.format || 'bgra8unorm';
  const vsBindings = parseBindings(vs.code);
  const psBindings = parseBindings(ps.code);
  const shift = state.psBindingOffset !== undefined
    ? state.psBindingOffset : maxBinding(vsBindings) + 1;
  const psCode = shiftBindings(ps.code, shift);

  const vsModule = device.createShaderModule({ code: vs.code, label: vs.label });
  const psModule = device.createShaderModule({ code: psCode, label: ps.label });
  for (const [mod, label] of [[vsModule, vs.label], [psModule, ps.label]]) {
    const info = await mod.getCompilationInfo();
    const errs = info.messages.filter((m) => m.type === 'error');
    if (errs.length) throw new Error(label + ': ' + errs[0].message);
  }

  const vis = GPUShaderStage.VERTEX | GPUShaderStage.FRAGMENT;
  const entries = [...layoutEntries(vsBindings, GPUShaderStage.VERTEX),
                   ...layoutEntries(psBindings, GPUShaderStage.FRAGMENT).map((e) => ({
                     ...e, binding: e.binding + shift,
                   }))];
  const bgl = device.createBindGroupLayout({ entries });
  const layout = device.createPipelineLayout({ bindGroupLayouts: [bgl] });

  let vertexBuffers = state.vertexBuffers;
  if (!vertexBuffers) {
    const vl = parseVertexLayout(vs.code);
    vertexBuffers = vl ? [{ arrayStride: vl.stride, stepMode: 'vertex', attributes: vl.attributes }] : [];
  }

  const ncol = Math.max(1, Math.min(state.colorCount || 1, 8));
  const bl = state.blend;
  const targets = [];
  for (let i = 0; i < ncol; i++) {
    const t = { format };
    if (bl && (bl.en & (1 << i))) {
      t.blend = {
        color: { srcFactor: bl.src, dstFactor: bl.dst, operation: bl.op },
        alpha: { srcFactor: bl.srcA, dstFactor: bl.dstA, operation: bl.opA },
      };
    }
    targets.push(t);
  }

  const descriptor = {
    layout,
    vertex: { module: vsModule, entryPoint: 'main', buffers: vertexBuffers },
    fragment: { module: psModule, entryPoint: 'main', targets },
    primitive: { topology: state.topology || 'triangle-list', cullMode: state.cullMode || 'none' },
    multisample: { count: state.sampleCount || 1 },
  };
  if (state.depth) {
    descriptor.depthStencil = {
      format: state.depth.format || 'depth32float',
      depthWriteEnabled: state.depth.write !== false,
      depthCompare: state.depth.compare || 'less',
    };
  }
  const pipeline = device.createRenderPipeline(descriptor);
  return { pipeline, bgl, vsBindings, psBindings, shift, psCode, vertexBuffers };
}
