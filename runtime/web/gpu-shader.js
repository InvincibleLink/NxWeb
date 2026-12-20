// Shared shader/pipeline helpers for the WebGPU path.
//
// The offline translation normalizes every resource of one shader module to
// @group(0) with dense bindings. WebGPU keys bindings per group, not per stage,
// so when a vertex and a fragment module are linked into one pipeline their
// binding numbers must not collide. The vertex module keeps its numbering; the
// fragment module is shifted past the vertex module's last binding.

import {BC4_BLOCK_FORMAT} from './gpu-bc4.js';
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

// Translated Maxwell shaders carry integer indices in float registers and
// recover them with bitcast<i32>. Fetch packed bytes as unsigned integers,
// preserving the register bits without normalizing or rounding the indices.
function linkByteInputs(code, buffers) {
  const locations = new Set();
  for (const buffer of buffers || []) {
    for (const attr of buffer?.attributes || []) {
      if (attr.format === 'uint8x2' || attr.format === 'uint8x4')
        locations.add(attr.shaderLocation);
    }
  }
  if (!locations.size) return code;

  // Limit changes to direct entry parameters. Output locations have a
  // separate namespace and may share the same numbers as the inputs.
  const entry = /@vertex\s+fn\s+main\s*\(/.exec(code);
  if (!entry) return code;
  const start = entry.index + entry[0].length;
  const end = parameterEnd(code, start - 1) - 1;
  const body = code.indexOf('{', end);
  if (body < 0) return code;

  const locals = [];
  const input = /@location\((\d+)\)\s*(\w+)\s*:\s*(vec[234]<f32>|f32\b)/g;
  const params = code.slice(start, end).replace(input, (original, loc, name, type) => {
    if (!locations.has(Number(loc))) return original;
    // Keep the original local name so the translated body stays intact.
    let raw = 'nxByteInput' + loc;
    while (code.includes(raw)) raw += 'X';
    locals.push('let ' + name + ' = bitcast<' + type + '>(' + raw + ');');
    return '@location(' + loc + ') ' + raw + ': ' + type.replace('f32', 'u32');
  });
  if (!locals.length) return code;
  return code.slice(0, start) + params + code.slice(end, body + 1) +
    '\n' + locals.join('\n') + '\n' + code.slice(body + 1);
}

// The translated BC4 encoder returns packed integer words in float
// registers. Only reinterpret the direct color result of the entry point.
// Other signatures remain subject to normal pipeline type validation.
function linkBlockOutput(code, formats) {
  if (formats?.length !== 1 || formats[0] !== BC4_BLOCK_FORMAT) return code;
  const entry = /@fragment\s+fn\s+main\s*\(/.exec(code);
  if (!entry) return code;
  const end = parameterEnd(code, entry.index + entry[0].length - 1);
  const result = /^\s*->\s*@location\(0\)\s*vec4<f32>\s*\{/.exec(code.slice(end));
  if (!result) return code;
  // Naga emits a wrapper around the translated shader. Keep the helper
  // functions and any subsequent entry points outside the replacement.
  const start = end + result[0].length;
  const close = code.indexOf('}', start);
  const body = code.slice(start, close);
  if (close < 0 || body.includes('{')) return code;
  const packed = body.replace(/\breturn\s+(\w+)\s*;/g, 'return bitcast<vec4<u32>>($1);');
  if (packed === body) return code;
  return code.slice(0, end) + result[0].replace('vec4<f32>', 'vec4<u32>') + packed + code.slice(close);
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
  const psCode = linkBlockOutput(shiftBindings(ps.code, shift), state.colorFormats);

  const linked = linkVertexInterpolation(vs.code, psCode);
  const vsCode = linkByteInputs(linked, state.vertexBuffers);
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
    const bs = bl && bl.states ? bl.states[i] : bl;
    if (colorOutputs.has(i) && bl && (bl.en & (1 << i)) && bs) {
      // WebGPU only permits One factors for min/max equations; NVN ignores
      // blend factors for those equations, so any bound factor is equivalent.
      const minmax = op => op === 'min' || op === 'max';
      t.blend = {
        color: { srcFactor: minmax(bs.op) ? 'one' : bs.src,
                 dstFactor: minmax(bs.op) ? 'one' : bs.dst, operation: bs.op },
        alpha: { srcFactor: minmax(bs.opA) ? 'one' : bs.srcA,
                 dstFactor: minmax(bs.opA) ? 'one' : bs.dstA, operation: bs.opA },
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
           interpolationAdjusted:linked!==vs.code };
}


/** Create one compute pipeline from a translated compute module. */
export async function createComputePipeline(device, cs) {
  const bindings = parseBindings(cs.code);
  const entries = layoutEntries(bindings, GPUShaderStage.COMPUTE);
  const bgl = device.createBindGroupLayout({ entries });
  const layout = device.createPipelineLayout({ bindGroupLayouts: [bgl] });
  const module = device.createShaderModule({ code: cs.code, label: cs.label });
  const info = await module.getCompilationInfo();
  const errs = info.messages.filter((m) => m.type === 'error');
  if (errs.length) throw new Error(cs.label + ': ' + errs[0].message);
  const pipeline = await device.createComputePipelineAsync({
    layout, compute: { module, entryPoint: 'main' },
  });
  return { pipeline, bgl, computeBindings: bindings, shift: 0 };
}
