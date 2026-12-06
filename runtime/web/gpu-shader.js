// Shared shader/pipeline helpers for the WebGPU path.
//
// The offline translation normalizes every resource of one shader module to
// @group(0) with dense bindings. WebGPU keys bindings per group, not per stage,
// so when a vertex and a fragment module are linked into one pipeline their
// binding numbers must not collide. The vertex module keeps its numbering; the
// fragment module is shifted past the vertex module's last binding.

import {linkVertexInterpolation} from './gpu-stage-io.js';
import {vertexFormatBytes} from './gpu-vertex.js';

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

export function viewDimension(type) {
  if (/^texture_1d/.test(type)) return '1d';
  if (/^texture_2d_array/.test(type) || /^texture_depth_2d_array/.test(type)) return '2d-array';
  if (/^texture_3d/.test(type)) return '3d';
  if (/^texture_cube_array/.test(type) || /^texture_depth_cube_array/.test(type)) return 'cube-array';
  if (/^texture_cube/.test(type) || /^texture_depth_cube/.test(type)) return 'cube';
  return '2d';
}

export function sampleType(type) {
  if (/^texture_depth/.test(type)) return 'depth';
  const integer=/<\s*(u32|i32)\s*>/.exec(type);
  if(integer)return integer[1]==='u32'?'uint':'sint';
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

function parameterEnd(code, open) {
  let end = open + 1, depth = 1;
  for (; end < code.length && depth; end++) {
    if (code[end] === '(') depth++;
    if (code[end] === ')') depth--;
  }
  return end;
}

/** Vertex buffer layouts (one tightly packed stream per shader location). */
export function parseVertexLayout(code) {
  const at = code.indexOf('@vertex');
  if (at < 0) return null;
  const open = code.indexOf('fn ', at);
  if (open < 0) return null;
  const paren = code.indexOf('(', open);
  if (paren < 0) return null;
  // Attributes contain parentheses too: the first ')' ends @location(...),
  // not the entry's parameter list.
  const sig = code.slice(paren + 1, parameterEnd(code, paren) - 1);
  const attrs = [];
  let offset = 0;
  LOC_PARAM.lastIndex = 0;
  let m;
  while ((m = LOC_PARAM.exec(sig)) !== null) {
    const format = vertexFormat(m[2]);
    if (!format) continue;
    const bytes = vertexFormatBytes(format);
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

/** Color locations returned by the fragment entry (empty for depth-only). */
export function parseFragmentOutputs(code) {
  const outputs = new Set();
  const at = code.indexOf('@fragment');
  const fn = at < 0 ? -1 : code.indexOf('fn ', at);
  const open = fn < 0 ? -1 : code.indexOf('(', fn);
  if (open < 0) return outputs;
  const end = parameterEnd(code, open);
  const body = code.indexOf('{', end);
  const signature = code.slice(end, body);
  const arrow = signature.indexOf('->');
  if (arrow < 0) return outputs;
  const result = signature.slice(arrow + 2).trim();
  const direct = /@location\((\d+)\)/.exec(result);
  if (direct) outputs.add(Number(direct[1]));
  else {
    const type = result.replace(/@\w+(?:\([^)]*\))?\s*/g, '').trim();
    if (!/^\w+$/.test(type)) return outputs;
    const struct = new RegExp('\\bstruct\\s+' + type + '\\s*\\{([\\s\\S]*?)\\}').exec(code);
    if (struct)
      for (const m of struct[1].matchAll(/@location\((\d+)\)/g)) outputs.add(Number(m[1]));
  }
  return outputs;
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

  const vsCode=linkVertexInterpolation(vs.code,psCode);
  const vsModule = device.createShaderModule({ code: vsCode, label: vs.label });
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

  const ncol = state.colorFormats?state.colorFormats.length:Math.max(0, Math.min(state.colorCount ?? 1, 8));
  const bl = state.blend;
  const colorOutputs = parseFragmentOutputs(psCode);
  const targets = [];
  for (let i = 0; i < ncol; i++) {
    const targetFormat=state.colorFormats?state.colorFormats[i]:format;
    if(!targetFormat){targets.push(null);continue;}
    // A depth-only or sparse-MRT fragment shader may leave an attachment
    // unwritten. WebGPU requires its write mask to be zero in that case.
    const t = { format:targetFormat, writeMask: colorOutputs.has(i) ? GPUColorWrite.ALL : 0 };
    if (colorOutputs.has(i) && bl && (bl.en & (1 << i))) {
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
    primitive: { topology: state.topology || 'triangle-list', cullMode: state.cullMode || 'none',
                 ...(state.stripIndexFormat ? { stripIndexFormat: state.stripIndexFormat } : {}) },
    multisample: { count: state.sampleCount || 1 },
  };
  if (state.depth) {
    descriptor.depthStencil = {
      format: state.depth.format || 'depth32float',
      depthWriteEnabled: state.depth.write !== false,
      depthCompare: state.depth.compare || 'less',
    };
  }
  // Synchronous creation can return an invalid pipeline and report the error
  // later, after it has entered the cache. Reject before caching/submission.
  const pipeline = await device.createRenderPipelineAsync(descriptor);
  return { pipeline, bgl, vsBindings, psBindings, shift, psCode, vertexBuffers,
           interpolationAdjusted:vsCode!==vs.code };
}
