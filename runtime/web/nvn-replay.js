// Replays NVN draw packets captured by runtime/src/nvn_hle.c into WebGPU.
//
// The runtime records one packet per nvnCommandBufferDraw* call with the
// command-buffer state that was live at submission: bound program, vertex
// attribute/stream arrays, vertex buffers, uniform buffers, textures, viewport,
// scissor and render targets. Each packet names guest addresses; this module
// resolves them through nx_nvn_g2p + nx_nvn_mem_addr and turns them into WebGPU
// buffers and draws.
//
// Replay closed guest frames into storage-backed targets. Only the explicit
// window image is presented when the module publishes swapchain identity.

import { BC4_BLOCK_FORMAT, bc4BlockTarget, isBc4BlockTarget } from './gpu-bc4.js';
import { DepthCopies } from './gpu-depth.js';
import { createComputePipeline, createPipeline, parseBindings, parseVertexLayout, viewDimension as bindingViewDimension,
         sampleType as bindingSampleType } from './gpu-shader.js';
import { supportBufferLayout, fillSupportBuffer } from './gpu-support.js';
import { explicitTextureLods, sampledTextureSamplers, sampledMipLimit } from './gpu-texture-lod.js';
import { textureArrayLayerSources } from './gpu-texture-layer.js';
import { vertexFormatBytes, repackVertexStream, vertexRequiredBytes } from './gpu-vertex.js';
import { texLayout, decodeTexture, uploadTexture, formatBinding, fmtInfo, depthFormat, textureExtent, swizzleString, convertRow } from './nvn-texture.js';

// NVN R16_UNORM is represented by R16Float in the color store.
// Its shader use determines whether a comparison view is also needed.
const R16_UNORM = 0x06;
const R16_COLOR = 'r16float';
const RGBA16_UNORM = 0x2a;
const NORM16_COLOR = 'rgba16unorm';

/* NVN_FORMAT_* -> [WebGPU vertex format, bytes]. Single-channel normalized and
   24-bit packed formats have no WebGPU equivalent and are omitted; an attribute
   with one of those falls back to the shader's own layout guess. */
const VERTEX_FMT = {
  0x0a: ['float32', 4], 0x0b: ['uint32', 4], 0x0c: ['sint32', 4],
  0x0d: ['unorm8x2', 2], 0x0e: ['snorm8x2', 2], 0x0f: ['uint8x2', 2], 0x10: ['sint8x2', 2],
  0x11: ['float16x2', 4], 0x12: ['unorm16x2', 4], 0x13: ['snorm16x2', 4],
  0x14: ['uint16x2', 4], 0x15: ['sint16x2', 4],
  0x16: ['float32x2', 8], 0x17: ['uint32x2', 8], 0x18: ['sint32x2', 8],
  0x22: ['float32x3', 12], 0x23: ['uint32x3', 12], 0x24: ['sint32x3', 12],
  0x25: ['unorm8x4', 4], 0x26: ['snorm8x4', 4], 0x27: ['uint8x4', 4], 0x28: ['sint8x4', 4],
  0x29: ['float16x4', 8], 0x2a: ['unorm16x4', 8], 0x2b: ['snorm16x4', 8], 0x2c: ['uint16x4', 8],
  0x2d: ['sint16x4', 8], 0x2e: ['float32x4', 16], 0x2f: ['uint32x4', 16],
  0x30: ['sint32x4', 16], 0x38: ['unorm8x4', 4],
  0x69: ['float32x4', 4, 'snorm1010102'],
};

const TOPOLOGY = {
  0: 'point-list', 1: 'line-list', 2: 'line-strip', 3: 'line-strip',
  4: 'triangle-list', 5: 'triangle-strip',
};

/* NVN blend enums (nvn_mtl.m's bfac/bop; the NVN headers use the same
   numbering): 1 zero, 2 one, 3 src, 4 1-src, 5 src-alpha, 6 1-src-alpha,
   7 dst-alpha, 8 1-dst-alpha, 9 dst, 10 1-dst, 11 src-alpha-saturate,
   0x61..0x64 constant color/alpha.  Equations: 1 add, 2 sub, 3 rsub,
   4 min, 5 max. */
const NVN_BLEND = {
  1: 'zero', 2: 'one', 3: 'src', 4: 'one-minus-src',
  5: 'src-alpha', 6: 'one-minus-src-alpha', 7: 'dst-alpha', 8: 'one-minus-dst-alpha',
  9: 'dst', 10: 'one-minus-dst', 11: 'src-alpha-saturated',
  0x61: 'constant', 0x62: 'one-minus-constant',
  0x63: 'constant', 0x64: 'one-minus-constant',
};
const NVN_BLEND_OP = { 1: 'add', 2: 'subtract', 3: 'reverse-subtract', 4: 'min', 5: 'max' };

// NVNdepthFunc uses one-based values. Test and write enable occupy
// bits 0 and 1 of the descriptor, followed by four comparison bits.
const DEPTH_COMPARE = [null, 'never', 'less', 'equal', 'less-equal',
                       'greater', 'not-equal', 'greater-equal', 'always'];

const INDEX_BYTES = [1, 2, 4];

function align4(n) { return (n + 3) & ~3; }

// WebGPU allows at most 10 storage buffers per shader stage on this adapter,
// while the guest compute shaders bind 12. Merge two lightly used buffers
// (cp_s3_ and cp_s11_) into cp_s0_ with constant element offsets baked into
// the translated WGSL and scatter/gather them on the host side.
function mergeComputeCode(code, base3, base11, base12) {
  const strip = (name, binding) => new RegExp(
    '@group\\(0\\)\\s*@binding\\(' + binding + '\\)\\s*\\n\\s*var<storage, read_write> ' +
    name + ': type_13;\\s*\\n');
  code = code.replace(strip('cp_s3_', 8), '');
  code = code.replace(strip('cp_s11_', 16), '');
  if (base12 !== undefined) code = code.replace(strip('cp_s12_', 17), '');
  code = code.replace(/cp_s3_\.member\[([^\]]+)\]/g,
    (_, e) => 'cp_s0_.member[u32(' + e + ') + ' + base3 + 'u]');
  code = code.replace(/cp_s11_\.member\[([^\]]+)\]/g,
    (_, e) => 'cp_s0_.member[u32(' + e + ') + ' + base11 + 'u]');
  if (base12 !== undefined) code = code.replace(/cp_s12_\.member\[([^\]]+)\]/g,
    (_, e) => 'cp_s0_.member[u32(' + e + ') + ' + base12 + 'u]');
  return code;
}

export class NvnReplayer {
  constructor(opts) {
    this.getModule = opts.getModule;
    this.getGpu = opts.getGpu;
    this.getManifest = opts.getManifest;
    this.programs = opts.programs;     /* prog -> { stages } */
    this.pipelines = opts.pipelines;   /* prog -> compiled vs/ps keys */
    this.compiled = opts.compiled;     /* key -> { code, stage } */
    this.push = opts.push || (() => {});
    this.traceWindow = !!opts.traceWindow;
    this.missingUniformNotes = new Set();
    this.pending = [];
    // Keep a multi-pass frame plus the next capture burst. The first
    // packet of the next frame closes the previous one, so the queue
    // needs headroom beyond a single frame even when replay is idle.
    this.pendingMax = 8192;
    this.partialBatches = 0;
    this.refreshPrograms = opts.refreshPrograms;
    this.programPending = opts.programPending;
    this.shaderDeadline = 0;
    this.shaderTimeouts = 0;
    this.inFlight = 0;
    this.busy = false;
    // This is a tick budget, not a bound on the size of a guest frame.
    this.maxDraws = 512;
    // Views can differ between render and present. Associate evidence with
    // the GPU allocation itself without keeping retired textures alive.
    this.depthCopies = new DepthCopies();
    // Sampling copies follow the lifetime of the source allocation. A new
    // guest texture at the same address must never reuse a retired copy.
    this.floatCopies = new WeakMap();
    this.floatPipelines = new Map();
    this.norm16CopyCount = 0;
    this.bc4Writes = 0;
    this.depthFloatCopyCount = 0;
    this.targetWriters = new WeakMap();
    this.queueStats = { oversized: 0, maxBatch: 0, dropped: 0 };
    this.frames = 0;
    this.draws = 0;
    this.skipped = 0;
    this.reasons = {};
    this.pipelineErrors = [];
    this.convertedVertexStreams = 0;
    this.convertedVertices = 0;
    this.interpolationLinks = 0;
    this.mixedTargetPipelines = 0;
    this.depthOnlyPasses = 0;
    this.depthClears = 0;
    this.depthModes = {};
    /* Bounded accounting for the scene compositor that feeds the window:
       it is recorded rarely, so distinguishing "never enqueued" from
       "enqueued but skipped/dropped" needs its own counters. */
    this.compositor = { enqueued: 0, drawn: 0 };
    this.computes = { enqueued: 0, drawn: 0 };
    this.mergedVertexStreams = 0;
    this.aliasedColorSlots = 0;
    this.bindingDiagnostics = [];
    this.feedbackDiagnostics = [];
    this.targetDiagnostics = [];
    this.textureViewFits = 0;
    this.uniforms = { support: 0, bound: 0, unbound: 0, c1: 0, reserved: 0, unreflected: 0, uploadFailed: 0 };
    this.c1Buffers = new WeakMap();
    /* First-use attachment state survives a frame split by pipeline budget. */
    this.frameTouched = new Map();
    this.uniformNotes = new Set();
    this.stats = { last: null };
    this.pipeCache = new Map();        /* layout signature -> pipeline | {error} */
    this.dummies = new Map();
    this.sampler = null;
    this.samplerCmp = null;
    this.texCache = new Map();         /* handle:guest -> { tex, view } | { fail } */
    this.smpCache = new Map();         /* sampler id -> GPUSampler */
    this.samplerDescriptors = new WeakMap();
    this.uniformSnapshots = new WeakMap();
    this.uniformSources = new WeakMap();
    this.store = new Map();            /* guest storage -> { tex, view } (RT and sampled share) */
    this.texUploaded = 0;
    this.texSkipped = 0;
    this.missing = new Set();          /* shader keys absent from the manifest */
    this.programMisses = {};           /* why each skipped program lacked a pipeline */
  }

  // Grant only as many packets as both queues can hold. A batch awaiting
  // compilation may still return its entire tail, so reserve it until submit.
  captureRoom(slots) {
    const room = this.pendingMax - this.pending.length - this.inFlight;
    // A full recording frame drains in renderPending. Granting even
    // one lookahead packet here would evict a still-needed draw.
    return Math.max(0, Math.min(slots, room));
  }

  enqueue(pkt) {
    // Clears participate in frame ordering without contributing geometry.
    if (pkt.depthClear === undefined && pkt.colorClear === undefined &&
        (!pkt.count || !pkt.prog)) return;
    if ((pkt.prog >>> 0) === 0xa538cc08) this.compositor.enqueued++;
    if (pkt.dispatch) this.computes.enqueued++;
    this.pending.push(pkt);
    if (this.pending.length > this.pendingMax) {
      this.pending.shift();
      this.recordDrops(1);
    }
  }

  // Queue pressure and skipped GPU calls are distinct. Count evictions even
  // when they occur during asynchronous pipeline compilation and retry.
  recordDrops(count) {
    if (!this.queueStats.dropped)
      this.push('[draw-queue] overflow capacity_u32=' + this.pendingMax);
    this.queueStats.dropped += count;
  }

  prependPending(packets) {
    if (!packets.length) return;
    // Preserve the existing retry priority. Arrivals during an await can
    // fill the space vacated by the batch, so they share the same hard cap.
    this.pending = packets.concat(this.pending);
    const excess = this.pending.length - this.pendingMax;
    if (excess > 0) {
      this.recordDrops(excess);
      this.pending.length = this.pendingMax;
    }
  }

  // The shader and draw rings have independent polling intervals. On the
  // first unresolved program, catch up once for the entire scheduled batch.
  // Leave the packets in order while their modules compile. A failed or
  // absent key must still reach the ordinary noProgram diagnostics.
  waitingForPrograms(count) {
    if (!this.refreshPrograms) return false;
    let refreshed = false;
    for (let i = 0; i < count; i++) {
      const prog = this.pending[i].prog;
      if (!prog || this.pipelines.has(prog)) continue;
      if (!refreshed) {
        this.refreshPrograms();
        refreshed = true;
      }
      if (this.programPending(prog)) {
        // Bound the entire batch wait below the producer's one-second
        // watchdog, including when a shader request never resolves.
        const now = performance.now();
        if (!this.shaderDeadline) this.shaderDeadline = now + 250;
        if (now < this.shaderDeadline) return true;
        if (!this.shaderTimeouts++)
          this.push('[draw-queue] shader wait expired prog=0x' + prog.toString(16));
        break;
      }
    }
    this.shaderDeadline = 0;
    return false;
  }

  // Inspect the next frame BEFORE slicing the queue. Otherwise a frame of
  // >= maxDraws packets is perpetually mistaken for the open recording tail.
  // Prefer a boundary within budget. A single larger closed frame may use
  // the bounded queue, without splitting passes or clearing targets twice.
  async renderPending(clear) {
    if (this.busy || !this.pending.length || !this.getGpu()) return;
    const queue = this.pending;
    let partial = false;
    let count = Math.min(this.maxDraws, queue.length);
    if (queue[0].frame !== undefined) {
      count = 0;
      // A frame transition at i closes packets [0, i). Stop at the
      // budget once a complete prefix exists. Only the first frame can
      // extend the scan past the budget, up to the queue's hard capacity.
      for (let i = 1; i < queue.length; i++) {
        if (queue[i].frame !== queue[i - 1].frame) {
          if (i <= this.maxDraws || !count) count = i;
        }
        if (count && i >= this.maxDraws) break;
      }
      // A full queue containing one open frame cannot receive its own
      // boundary. Submit a prefix, retaining the tail and attachment state
      // until the next frame arrives. Never display that prefix on its own.
      if (!count) {
        if (queue.length < this.pendingMax) return;
        count = Math.floor(queue.length / 2);
        partial = true;
      }
    }
    if (this.waitingForPrograms(count)) return;
    if (partial && !this.partialBatches++)
      this.push('[draw-queue] partial frame_u32=' + queue[0].frame + ' packets_u32=' + count);
    // The first oversized frame is useful evidence in real scenes.
    // Later frames contribute to the counters without per-frame logging.
    this.queueStats.maxBatch = Math.max(this.queueStats.maxBatch, count);
    if (!partial && count > this.maxDraws && ++this.queueStats.oversized === 1)
      this.push('[draw-queue] closed frame_u32=' + queue[0].frame + ' packets_u32=' + count);
    // The scheduler owns the tail here. Direct render callers still
    // need to separate their newest, potentially open frame.
    this.inFlight = count;
    try {
      await this.render(queue.splice(0, count), clear, true, partial);
    } finally {
      this.inFlight = 0;
    }
  }

  skip(reason) {
    this.skipped++;
    this.reasons[reason] = (this.reasons[reason] || 0) + 1;
  }

  /* Guest address -> wasm heap offset (HEAPU8 index), or -1. */
  hostOffset(guest) {
    const m = this.getModule();
    if (!m || !m.HEAPU8) return -1;
    const lo = guest >>> 0, hi = Math.floor(guest / 4294967296);
    let off;
    if (typeof m._nx_nvn_g2p === 'function') {
      off = m._nx_nvn_g2p(lo, hi) >>> 0;
    } else {
      const size = Number(m._nx_nvn_mem_size()) >>> 0;
      off = lo < size && !hi ? lo : 0xffffffff;
    }
    if (off === 0xffffffff) return -1;
    const base = Number(m._nx_nvn_mem_addr()) >>> 0;
    const host = (base + off) >>> 0;
    return host < m.HEAPU8.length ? host : -1;
  }

  guestBuffer(device, guest, len, usage, minSize = 0, capture = null) {
    const m = this.getModule();
    const host = this.hostOffset(guest);
    if (host < 0) return null;
    const heap = m.HEAPU8;
    len = Math.min(len >>> 0, heap.length - host);
    if (!len) return null;
    const size = Math.max(4, align4(len), minSize);
    const buf = device.createBuffer({ size, usage, mappedAtCreation: true });
    const mapped = new Uint8Array(buf.getMappedRange());
    mapped.set(heap.subarray(host, host + len));
    if (capture) capture(buf, mapped.slice(0,len), {guest,host,
      physical:host-(Number(m._nx_nvn_mem_addr())>>>0),length:len});
    buf.unmap();
    return buf;
  }

  /* ---------- textures ----------
     The runtime keeps a table of registered pool textures and resolves a
     NVNtextureHandle (texture id | sampler id << 20) to the descriptor it was
     registered with. The descriptor words are documented next to
     nx_nvn_tex_desc() in runtime/src/nvn_hle.c. */

  textureDesc(handle, serial) {
    const m = this.getModule();
    if (!m || typeof m._nx_nvn_tex_desc !== 'function') return null;
    const lo = handle >>> 0, hi = Math.floor(handle / 4294967296);
    /* A per-bind descriptor serial is authoritative: ids and texture objects
       are both reused by the guest, so resolving the id now can hit a
       different texture than the draw bound. */
    const ok = serial && typeof m._nx_nvn_tex_snap === 'function'
      ? m._nx_nvn_tex_snap(serial)
      : m._nx_nvn_tex_desc(lo, hi);
    const addr = Number(m._nx_nvn_tex_scratch()) >>> 0;
    if (!addr) return null;
    const u = new Uint32Array(m.HEAPU8.buffer, addr, 24);
    if (!ok) {
      /* Status word (u[22]): 2 id, 3 not registered, 4 no object, 5 no
         dimensions, 6 pool without storage. One line per status. */
      this.descFail = this.descFail || {};
      const st = u[22];
      if (!this.descFail[st]) {
        this.descFail[st] = 1;
        this.push('nvn-replay: texture desc fail status=' + st + ' id=' + (lo & 0xfffff) +
                  ' has=' + u[2] + ' reg=' + (u[23] >>> 0).toString(16) +
                  ' fmt=0x' + u[4].toString(16) +
                  ' ' + u[6] + 'x' + u[7] + ' storage=0x' + u[0].toString(16));
      }
      return null;
    }
    const guest = u[0] + u[1] * 4294967296;
    const host = this.hostOffset(guest);
    if (host < 0) return null;
    return {
      guest, host, size: u[2] + u[3] * 4294967296,
      format: u[4], target: u[5], width: u[6], height: u[7], depth: u[8],
      levels: u[9], samples: u[10], stride: u[11], flags: u[12],
      pkg_block_h: u[13],
      swizzle: [u[14] & 15, (u[14] >>> 4) & 15, (u[14] >>> 8) & 15, (u[14] >>> 12) & 15],
      view: { baseLevel: u[15], levels: u[16], minLayer: u[17], layers: u[18],
              format: u[19] === 0xffffffff ? -1 : u[19], target: u[20] === 0xffffffff ? null : u[20],
              swizzle: u[21] === 0xffffffff ? null
                : [u[21] & 15, (u[21] >>> 4) & 15, (u[21] >>> 8) & 15, (u[21] >>> 12) & 15] },
    };
  }

  /* One GPUTexture per guest storage range. A render target and a sampled
     texture that name the same storage are the same image; looking the store
     up first is also what keeps sampling a just-rendered target correct. */
  storageKey(desc, wgsl) {
    const extent = textureExtent(desc);
    return desc.guest + ':' + desc.width + 'x' + desc.height + ':' + wgsl + ':' +
      (extent ? extent.dimension + ':' + extent.size[2] : desc.target + ':' + desc.depth) +
      ':' + Math.max(1, desc.levels || 1);
  }

  /* Storage address -> first uploaded texture (see the present handler). */
  presentedEntry(guest) {
    const pfx = guest + ':';
    for (const [k, e] of this.store) if (k.startsWith(pfx) && e.view) return e;
    return null;
  }

  // Native normalized attachments can be filtered through an RGBA32F
  // copy on devices with both capabilities. The copy uses 2D layer views,
  // so volumes must stay on the unsupported path.
  bindingFor(desc) {
    if (desc.format === RGBA16_UNORM) {
      const features = this.getGpu()?.device?.features;
      if (desc.target === 2 || !features?.has('texture-formats-tier1') ||
          !features.has('float32-filterable')) return null;
    }
    return formatBinding(desc.format);
  }

  textureFor(device, handle, serial, dimension, mipLimit = null, layerLimit = null) {
    const desc = this.textureDesc(handle, serial);
    if (!desc) { this.texSkipped++; return null; }
    const fb = this.bindingFor(desc);
    if (!fb) {
      this.texSkipped++;
      if (!this.fmtLogged) {
        this.fmtLogged = 1;
        this.push('nvn-replay: unsupported texture format 0x' + desc.format.toString(16));
      }
      return null;
    }
    const key = this.storageKey(desc, fb.wgsl);
    const hit = this.store.get(key);
    if (hit) return this.sampledView(hit, desc, dimension, mipLimit, layerLimit);
    const layout = texLayout(desc);
    const decoded = decodeTexture(desc, layout, this.getModule().HEAPU8, desc.host);
    if (!decoded) {
      this.texSkipped++;
      if (this.texSkipped === 1)
        this.push('nvn-replay: texture decode skip handle=' + (handle >>> 0).toString(16) +
                  ' serial=' + (serial >>> 0) + ' fmt=0x' + desc.format.toString(16) + ' ' +
                  desc.width + 'x' + desc.height + ' flags=0x' + desc.flags.toString(16));
      return null;
    }
    try {
      /* Bounded diagnosis: is the guest storage (or the decode) all zero?
         Sampling every 17th byte is enough to tell a black texture apart. */
      if ((this.texLogged || 0) < 12) {
        this.texLogged = (this.texLogged || 0) + 1;
        let nz = 0, tot = 0;
        for (const lvl of decoded.levels)
          for (const plane of lvl.planes)
            for (let i = 0; i < plane.length; i += 17) { tot++; if (plane[i]) nz++; }
        this.push('[texd] fmt=0x' + desc.format.toString(16) + ' ' + desc.width + 'x' +
                  desc.height + ' guest=' + (desc.guest >>> 0).toString(16) +
                  ' nz=' + (tot ? (100 * nz / tot).toFixed(1) : '?') + '%');
      }
      const tex = uploadTexture(device, decoded);
      const entry = { tex, view: tex.createView({ dimension: decoded.viewDimension }), format: decoded.format,
                      width: decoded.width, height: decoded.height,
                      refresh: { desc, host: desc.host, size: layout.size } };
      entry.sig = this.storageSig(desc.host, layout.size);
      this.store.set(key, entry);
      this.texUploaded++;
      if (this.texUploaded === 1)
        this.push('nvn-replay: first texture ' + decoded.width + 'x' + decoded.height +
                  ' ' + decoded.format + ' (' + desc.width + 'x' + desc.height +
                  ' fmt 0x' + desc.format.toString(16) + ')');
      return this.sampledView(entry, desc, dimension, mipLimit, layerLimit);
    } catch (e) {
      this.texSkipped++;
      if (this.texSkipped === 1)
        this.push('nvn-replay: texture upload error: ' + String((e && e.message) || e).slice(0, 200));
      return null;
    }
  }

  sampledView(entry, desc, requestedDimension, mipLimit = null, layerLimit = null) {
    const v = desc.view || {};
    const extent = textureExtent({ ...desc, target: v.target ?? desc.target });
    const native = extent ? extent.viewDimension : entry.tex.dimension;
    let dimension = native;
    // Maxwell's sampling instruction carries its own dimension. A cube is
    // six 2D layers: the same storage can be read as one cube-array element,
    // or a non-array 2D instruction reads the first selected layer. Only fit
    // compatible 2D-family views; a 3D/2D mismatch remains visible to validation.
    const family = ['2d', '2d-array', 'cube', 'cube-array'];
    const baseLayer = v.minLayer || 0;
    const layers = v.layers || entry.tex.depthOrArrayLayers - baseLayer;
    if (requestedDimension && family.includes(native) && family.includes(requestedDimension) &&
        entry.tex.dimension === '2d' &&
        (!requestedDimension.startsWith('cube') ||
         (entry.tex.width === entry.tex.height && layers >= 6 && layers % 6 === 0)))
      dimension = requestedDimension;
    const baseMipLevel = v.baseLevel || 0;
    const descriptor = { dimension, baseMipLevel,
      mipLevelCount: v.levels || entry.tex.mipLevelCount - baseMipLevel };
    if (Number.isInteger(mipLimit) && mipLimit > 0)
      descriptor.mipLevelCount = Math.min(descriptor.mipLevelCount,mipLimit);
    if (dimension !== '3d' && dimension !== '1d') {
      descriptor.baseArrayLayer = v.minLayer || 0;
      descriptor.arrayLayerCount = dimension === '2d' ? 1 : dimension === 'cube' ? 6 :
        v.layers || entry.tex.depthOrArrayLayers - descriptor.baseArrayLayer;
    }
    if (dimension === '2d-array' && Number.isInteger(layerLimit) && layerLimit > 0)
      descriptor.arrayLayerCount = Math.min(descriptor.arrayLayerCount,layerLimit);
    const sw = swizzleString(v.swizzle || desc.swizzle);
    // Comparison sampling reads the depth aspect, including on packed
    // depth/stencil textures. Color swizzles do not apply to depth values.
    if (entry.depth) descriptor.aspect = 'depth-only';
    else if (sw) descriptor.swizzle = sw;
    const key = JSON.stringify(descriptor);
    if (!entry.sampledViews) entry.sampledViews = new Map();
    if (!entry.sampledViews.has(key)) {
      entry.sampledViews.set(key, { ...entry, view: entry.tex.createView(descriptor), viewDimension: dimension,
        sampledRange: {baseMipLevel,mipLevelCount:descriptor.mipLevelCount,
          baseArrayLayer:descriptor.baseArrayLayer,arrayLayerCount:descriptor.arrayLayerCount} });
      if (dimension !== native) this.textureViewFits++;
      if (entry.sampledViews.size > 64) entry.sampledViews.delete(entry.sampledViews.keys().next().value);
    }
    return entry.sampledViews.get(key);
  }

  /* Render-target texture: same store, created as an attachment (no upload). */
  attachmentView(entry, serial) {
    const desc = this.textureDesc(0, serial);
    const v = (desc && desc.view) || {};
    const level = v.baseLevel || 0, layer = v.minLayer || 0;
    const volume = entry.tex.dimension === '3d';
    // Even a 3D slice needs an independent first-use key. WebGPU takes
    // depthSlice on the pass, but we keep one cached view per slice here.
    const key = level + ':' + layer;
    if (!entry.attachments) entry.attachments = new Map();
    let view = entry.attachments.get(key);
    if (!view) {
      const descriptor = { dimension: volume ? '3d' : '2d', baseMipLevel: level, mipLevelCount: 1 };
      if (!volume) { descriptor.baseArrayLayer = layer; descriptor.arrayLayerCount = 1; }
      view = entry.tex.createView(descriptor);
      entry.attachments.set(key, view);
    }
    return view;
  }

  targetTexture(device, serial) {
    const why = (k) => { this.rtWhy = this.rtWhy || {}; this.rtWhy[k] = (this.rtWhy[k] || 0) + 1;
                         this.rtFail = (this.rtFail || 0) + 1;
      const id=k+':'+desc?.target+':'+desc?.width+':'+desc?.height+':'+desc?.view?.format;
      if (this.targetDiagnostics.length<8 && !this.targetDiagnostics.some(d=>d.id===id)) {
        const note={id,reason:k,serial,desc};this.targetDiagnostics.push(note);
        this.push('[tex-target] '+JSON.stringify(note));
      }
    };
    const desc = this.textureDesc(0, serial);
    if (!desc) { why('noDesc'); return null; }
    /* WebGPU only supports sampleCount 4; NVN samples >= 2 map to it. The
       storage-keyed entry stays the singl-sampled resolve target so sampling
       and blitting keep working unchanged. */
    const msaa = desc.samples > 1 ? 4 : 1;
    const fb = this.bindingFor(desc);
    if (isBc4BlockTarget(desc, device)) {
      // Keep the authoritative compressed allocation in the texture store.
      // Decode an unseen volume first so partial writes preserve guest data.
      const storage = this.storageKey(desc, fb.wgsl);
      if (!this.store.has(storage)) this.textureFor(device, 0, serial, '3d');
      const volume = this.store.get(storage);
      if (!volume) { why('bc4Source'); return null; }
      return bc4BlockTarget(device, volume, desc.view);
    }
    if (!fb || fb.block) { why('fmt' + (desc.format >>> 0).toString(16)); return null; }
    const key = this.storageKey(desc, fb.wgsl);
    const hit = this.store.get(key);
    if (hit) return hit;
    try {
      const extent = textureExtent(desc);
      if (!extent) { why('target' + desc.target); return null; }
      const tex = device.createTexture({
        size: extent.size, dimension: extent.dimension, format: fb.wgsl,
        mipLevelCount: Math.max(1, desc.levels || 1),
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING |
               GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST,
      });
      const entry = { tex, view: tex.createView({ dimension: extent.viewDimension }), format: fb.wgsl,
                      width: desc.width, height: desc.height, rt: true };
      if (msaa > 1) {
        try {
          entry.msaa = device.createTexture({
            size: [desc.width, desc.height, 1], format: fb.wgsl, sampleCount: msaa,
            usage: GPUTextureUsage.RENDER_ATTACHMENT });
          entry.msaaView = entry.msaa.createView();
        } catch (e) { why('msaaCreate' + fb.wgsl); return null; }
      }
      this.store.set(key, entry);
      this.rtCreated = (this.rtCreated || 0) + 1;
      if (this.rtCreated === 1)
        this.push('nvn-replay: first render target ' + desc.width + 'x' + desc.height +
                  ' ' + fb.wgsl + ' (fmt 0x' + desc.format.toString(16) + ')');
      return entry;
    } catch (e) {
      why('error');
      if (this.rtFail === 1)
        this.push('nvn-replay: render target error: ' + String((e && e.message) || e).slice(0, 200));
      return null;
    }
  }

  /* Cheap fingerprint of a guest storage range: catches a pool that the game
     fills after the first bind (file reads, CPU decode) without uploading
     every frame. */
  storageSig(host, size) {
    const heap = this.getModule().HEAPU8;
    const dv = new DataView(heap.buffer);
    let h = 2166136261;
    const n = Math.max(1, Math.min(128, Math.floor(size / 4)));
    const step = Math.max(4, Math.floor(size / n / 4) * 4);
    for (let i = 0; i < n; i++) {
      const off = host + i * step;
      if (off + 4 > heap.length) break;
      h ^= dv.getUint32(off, true);
      h = Math.imul(h, 16777619);
    }
    return (h ^ (size >>> 0)) >>> 0;
  }

  /* Re-upload sampled textures whose guest bytes changed. */
  refreshTextures(device) {
    const heap = this.getModule().HEAPU8;
    for (const [key, e] of this.store) {
      if (!e.refresh) continue;
      const { desc, host, size } = e.refresh;
      if (host < 0 || host + size > heap.length) continue;
      const sig = this.storageSig(host, size);
      if (sig === e.sig) continue;
      e.sig = sig;
      const decoded = decodeTexture(desc, texLayout(desc), heap, host);
      if (!decoded) continue;
      try {
        if (decoded.mipLevelCount === e.tex.mipLevelCount &&
            decoded.depthOrArrayLayers === e.tex.depthOrArrayLayers)
          uploadTexture(device, decoded, e.tex);
        else {
          const t = uploadTexture(device, decoded);
          e.tex = t; e.view = t.createView();
        }
        this.texRefreshed = (this.texRefreshed || 0) + 1;
      } catch (err) { /* keep the old contents */ }
    }
  }

  /* Descriptor from an NVNtexture pointer into a plain object. */
  descFromPtr(ptr, snapshot = 0) {
    const m = this.getModule();
    if (!m || !ptr) return null;
    if (snapshot ? !m._nx_nvn_tex_snap?.(snapshot) : !m._nx_nvn_tex_ptr_desc?.(ptr, 0)) return null;
    const sc = Number(m._nx_nvn_tex_scratch()) >>> 0;
    const w = new Uint32Array(m.HEAPU8.buffer, sc, 24);
    const fb = this.bindingFor({ format: w[4], target: w[5] });
    if (!fb) return null;
    const storage = w[0] + w[1] * 4294967296;
    return { storage, guest: storage, width: w[6], height: w[7], depth: w[8], target: w[5],
             levels: Math.max(1, w[9]), format: w[4], wgsl: fb.wgsl };
  }

  /* Create/lookup a texture for a descriptor without uploading guest bytes. */
  ensureStoreTexture(device, d) {
    if (!d || !d.width || !d.height) return null;
    const key = this.storageKey(d, d.wgsl);
    const hit = this.store.get(key);
    if (hit) return hit;
    try {
      const extent = textureExtent(d), fb = this.bindingFor(d);
      if (!fb || !extent) return null;
      const tex = device.createTexture({
        size: extent.size, dimension: extent.dimension, format: d.wgsl, mipLevelCount: d.levels,
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST |
               GPUTextureUsage.COPY_SRC |
               (fb.block || d.wgsl === 'rgb9e5ufloat' || extent.dimension === '1d' ? 0 : GPUTextureUsage.RENDER_ATTACHMENT),
      });
      const e = { tex, view: tex.createView({ dimension: extent.viewDimension }), format: d.wgsl,
                  width: d.width, height: d.height };
      this.store.set(key, e);
      return e;
    } catch (err) { return null; }
  }

  /* Apply nvnCommandBufferCopyTextureToTexture records. */
  drainCopies(device) {
    const m = this.getModule();
    if (!m || typeof m._nx_nvn_tex_copy_addr !== 'function') return;
    const addr = Number(m._nx_nvn_tex_copy_addr()) >>> 0;
    const count = Number(m._nx_nvn_tex_copy_count()) >>> 0;
    const size = Number(m._nx_nvn_tex_copy_size()) >>> 0;
    const cap = Number(m._nx_nvn_tex_copy_cap()) >>> 0;
    if (!addr || !size) return;
    if (this.copiesSeen === undefined || count - this.copiesSeen > cap)
      this.copiesSeen = Math.max(0, count - cap);
    if (count === this.copiesSeen) return;
    const u = new Uint32Array(m.HEAPU8.buffer, addr, (cap * size) / 4);
    const enc = device.createCommandEncoder();
    let n = 0;
    for (let i = this.copiesSeen; i < count; i++) {
      const o = ((i % cap) * size) / 4;
      const src = u[o + 1], dst = u[o + 2];
      const sx = u[o + 4] | 0, sy = u[o + 5] | 0, sz = u[o + 6] | 0;
      const sw = u[o + 7] | 0, sh = u[o + 8] | 0, sd = u[o + 9] | 0;
      const dx = u[o + 10] | 0, dy = u[o + 11] | 0, dz = u[o + 12] | 0;
      const se = this.ensureStoreTexture(device, this.descFromPtr(src));
      const de = this.ensureStoreTexture(device, this.descFromPtr(dst));
      if (!se || !de) continue;
      const w = sw || de.width, h = sh || de.height, d = sd || 1;
      try {
        enc.copyTextureToTexture({ texture: se.tex, mipLevel: 0, origin: [sx, sy, sz] },
                                 { texture: de.tex, mipLevel: 0, origin: [dx, dy, dz] },
                                 [Math.min(w, se.width), Math.min(h, se.height), d]);
        n++;
      } catch (err) { /* formats/extents differ */ }
    }
    if (n) {
      device.queue.submit([enc.finish()]);
      this.copiesApplied = (this.copiesApplied || 0) + n;
      if (this.copiesApplied === n)
        this.push('nvn-replay: first texture copy ' + n + ' applied');
    }
    this.copiesSeen = count;
  }

  /* Apply nvnTextureWriteTexels records to WebGPU textures. The source rows
     are linear, exactly what writeTexture wants, so no swizzle is needed. */
  drainWrites(device) {
    const m = this.getModule();
    if (!m || typeof m._nx_nvn_tex_write_addr !== 'function') return;
    const addr = Number(m._nx_nvn_tex_write_addr()) >>> 0;
    const count = Number(m._nx_nvn_tex_write_count()) >>> 0;
    const size = Number(m._nx_nvn_tex_write_size()) >>> 0;
    const cap = Number(m._nx_nvn_tex_write_cap()) >>> 0;
    const version = m._nx_nvn_tex_write_version?.() || 1;
    if (!addr || !size || !cap || !count) { this.writesSeen = count; return; }
    if (this.writesSeen === undefined || count - this.writesSeen > cap)
      this.writesSeen = Math.max(0, count - cap);
    if (count === this.writesSeen) return;
    const u = new Uint32Array(m.HEAPU8.buffer, addr, (cap * size) / 4);
    const heap = m.HEAPU8;
    let applied = 0, seen = this.writesSeen;
    for (let i = this.writesSeen; i < count; i++) {
      const o = ((i % cap) * size) / 4;
      // The count reserves a slot; its release-published sequence commits it.
      if (version >= 2 && Atomics.load(u, o) !== ((i + 1) >>> 0)) break;
      const r = u.slice(o, o + size / 4);
      if (version >= 2 && Atomics.load(u, o) !== r[0]) break;
      seen = i + 1;
      const texPtr = r[1], snapshot = version >= 2 ? r[11] : 0;
      const d = version >= 2 && !snapshot ? null : this.descFromPtr(texPtr, snapshot);
      const note = { sequence: i + 1, texture: texPtr, snapshot,
        target: d?.target, format: d?.format, width: d?.width, height: d?.height, depth: d?.depth,
        level: r[2], layer: r[3], region: [...r.slice(5,11)].map((v) => v | 0) };
      this.writeHistory ||= [];
      this.writeHistory.push(note);
      if (this.writeHistory.length > 8) this.writeHistory.shift();
      const fail = (reason) => {
        this.skip(reason);
        this.writeDiagnostics ||= [];
        if (this.writeDiagnostics.length < 8) {
          this.writeDiagnostics.push({...note,reason});
          this.push('[tex-write] ' + JSON.stringify({...note,reason}));
        }
      };
      if (!d) { fail('textureWriteDescriptor'); continue; }
      const e = this.ensureStoreTexture(device, d);
      if (!e) { fail('textureWriteTarget'); continue; }
      const level = r[2], layer = r[3];
      const [x,y,z,cw,ch,cd] = note.region;
      const mw = Math.max(1,e.tex.width >> level), mh = Math.max(1,e.tex.height >> level);
      const md = e.tex.dimension === '3d' ? Math.max(1,e.tex.depthOrArrayLayers >> level) : e.tex.depthOrArrayLayers;
      if (level >= e.tex.mipLevelCount || x < 0 || y < 0 || z < 0 || cw <= 0 || ch <= 0 || cd <= 0 ||
          x + cw > mw || y + ch > mh || layer + z + cd > md) {
        fail('textureWriteRegion'); continue;
      }
      const info = fmtInfo(d.format), fb = formatBinding(d.format);
      const rowBytes = Math.ceil(cw / info.bw) * info.bpb, rows = Math.ceil(ch / info.bh);
      if (!info.bpb || x % info.bw || y % info.bh ||
          (cw % info.bw && x + cw !== mw) || (ch % info.bh && y + ch !== mh)) {
        fail('textureWriteRegion'); continue;
      }
      const signed64 = (index) => Number(BigInt.asIntN(64, BigInt(r[index]) | BigInt(r[index+1]) << 32n));
      const strideRow = signed64(14) || rowBytes, strideImg = signed64(16) || strideRow * rows;
      const src = r[12] + r[13] * 4294967296;
      const host = this.hostOffset(src);
      const raw = ['raw','copy','rgba16f'].includes(fb.kind);
      const outRow = raw ? rowBytes : cw * (['r16','f32r16'].includes(fb.kind) ? 2 : 4);
      const bytes = outRow * rows * cd;
      if (host < 0 || !Number.isSafeInteger(bytes) || bytes > heap.length) {
        fail('textureWriteData'); continue;
      }
      // Repack block rows/slices: NVN image stride can include arbitrary padding
      // (or be negative), while WebGPU expresses it as a whole row count.
      const data = new Uint8Array(bytes);
      let valid = true;
      for (let slice = 0; slice < cd && valid; slice++) for (let row = 0; row < rows; row++) {
        const offset = host + slice * strideImg + row * strideRow;
        const dest = (slice * rows + row) * outRow;
        if (offset < 0 || offset + rowBytes > heap.length) { valid = false; break; }
        if (raw) data.set(heap.subarray(offset,offset + rowBytes),dest);
        else if (!convertRow(fb.kind,heap,offset,cw,data,dest,true)) { valid = false; break; }
      }
      if (!valid) { fail('textureWriteData'); continue; }
      try {
        device.queue.writeTexture({ texture:e.tex, mipLevel:level, origin:[x,y,layer+z] }, data,
          { bytesPerRow:outRow, rowsPerImage:rows },
          { width:Math.ceil(cw/info.bw)*info.bw, height:rows*info.bh, depthOrArrayLayers:cd });
        applied++;
      } catch (err) { fail('textureWriteError'); }
    }
    this.writesSeen = seen;
    this.writesApplied = (this.writesApplied || 0) + applied;
  }

  // Depth storage follows the same physical layout across a single-layer
  // render view and the array view used by a later shadow lookup. Include
  // sample count so multisample attachments cannot alias a single-sample read.
  depthKey(desc, samples) {
    return 'd:' + this.storageKey(desc, depthFormat(desc.format)) + ':' + samples;
  }

  // Prepare only reflected inputs before opening the consumer pass. An
  // attachment can be written again between passes in the same submission.
  prepareFloatReads(device, encoder, items) {
    let prepared;
    for (const { p, pipe } of items) {
      if (!p.tex?.length) continue;
      if (!pipe.floatInputs) {
        pipe.floatInputs = this.planFor(pipe).filter(b => b.space === 'texture' &&
          bindingSampleType(b.wgslType) !== 'depth');
      }
      for (const b of pipe.floatInputs) {
        const ord = this.textureOrdinal(pipe, b);
        const bound = p.tex.find(t => t.stage === b.stage && t.idx === ord);
        const desc = bound && this.textureDesc(bound.handle, bound.serial);
        if (!desc) continue;
        const normalized = desc.format === RGBA16_UNORM;
        let src;
        if (normalized) {
          // Resolve CPU uploads as well as prior attachment writes. The
          // native texture remains authoritative for subsequent blending.
          src = this.store.get(this.storageKey(desc, NORM16_COLOR)) ||
            this.textureFor(device, bound.handle, bound.serial);
        } else if (depthFormat(desc.format)) {
          src = this.store.get(this.depthKey(desc, 1));
        }
        if (!src?.tex) continue;
        if (!prepared) prepared = new Set();
        if (prepared.has(src.tex)) continue;
        prepared.add(src.tex);
        this.copyToFloat(device, encoder, src.tex, normalized);
      }
    }
  }

  copyToFloat(device, encoder, srcTex, normalized) {
    // All 65,536 normalized codes must remain distinguishable. Half floats
    // suffice for depth sampling but would merge adjacent color values.
    const format = normalized ? 'rgba32float' : R16_COLOR;
    let pipeline = this.floatPipelines.get(format);
    if (!pipeline) {
      const sourceType = normalized ? 'texture_2d<f32>' : 'texture_depth_2d';
      const load = 'textureLoad(src, vec2<i32>(p.xy), 0)';
      const module = device.createShaderModule({ code: `
        @group(0) @binding(0) var src: ${sourceType};
        @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
          let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
          return vec4(p[i],0.,1.);
        }
        @fragment fn fs(@builtin(position) p: vec4<f32>) -> @location(0) vec4<f32> {
          return ${normalized ? load : `vec4<f32>(${load}, 0., 0., 1.)`};
        }` });
      // A normalized source permits textureLoad but cannot be bound to
      // the game's filtering sampler. Only the destination uses that layout.
      const layout = device.createBindGroupLayout({entries: [{
        binding: 0, visibility: GPUShaderStage.FRAGMENT,
        texture: {sampleType: normalized ? 'unfilterable-float' : 'depth'},
      }]});
      pipeline = device.createRenderPipeline({
        layout: device.createPipelineLayout({bindGroupLayouts: [layout]}),
        vertex: { module, entryPoint: 'vs' },
        fragment: { module, entryPoint: 'fs', targets: [{ format }] },
      });
      this.floatPipelines.set(format, pipeline);
    }
    let entry = this.floatCopies.get(srcTex);
    if (!entry) {
      const tex = device.createTexture({
        size: [srcTex.width, srcTex.height, srcTex.depthOrArrayLayers],
        format, mipLevelCount: srcTex.mipLevelCount,
        usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING |
               GPUTextureUsage.COPY_SRC,
      });
      const planes = [];
      for (let mip = 0; mip < srcTex.mipLevelCount; mip++)
        for (let layer = 0; layer < srcTex.depthOrArrayLayers; layer++) {
          const view = { dimension: '2d', baseMipLevel: mip, mipLevelCount: 1,
                         baseArrayLayer: layer, arrayLayerCount: 1 };
          const plane = { sview: srcTex.createView(view), dview: tex.createView(view), group: null };
          plane.group = device.createBindGroup({ layout: pipeline.getBindGroupLayout(0),
            entries: [{ binding: 0, resource: plane.sview }] });
          planes.push(plane);
        }
      entry = { tex, planes, format, width: srcTex.width, height: srcTex.height };
      this.floatCopies.set(srcTex, entry);
    }
    for (const plane of entry.planes) {
      const pass = encoder.beginRenderPass({ colorAttachments: [{
        view: plane.dview, clearValue: { r: 0, g: 0, b: 0, a: 1 },
        loadOp: 'clear', storeOp: 'store' }] });
      pass.setPipeline(pipeline);
      pass.setBindGroup(0, plane.group);
      pass.draw(3);
      pass.end();
    }
    if (normalized) {
      if (++this.norm16CopyCount === 1)
        this.push('[tex-sample] rgba16unorm to rgba32float ' + srcTex.width + 'x' + srcTex.height);
    } else this.depthFloatCopyCount++;
    return entry;
  }

  prepareDepthCopies(device, encoder, items) {
    let prepared;
    for (const { p, pipe } of items) {
      if (!p.tex?.length) continue;
      // The reflected plan is stable for a compiled pipeline. Cache the
      // subset so draws with ordinary textures avoid rescanning WGSL.
      if (!pipe.depthInputs) {
        pipe.depthInputs = this.planFor(pipe).filter(b => b.space === 'texture' &&
          bindingSampleType(b.wgslType) === 'depth');
      }
      for (const b of pipe.depthInputs) {
        const idx = this.textureOrdinal(pipe, b);
        const bound = p.tex.find(t => t.stage === b.stage && t.idx === idx);
        const desc = bound && this.textureDesc(bound.handle, bound.serial);
        // Only R16_UNORM requires the color-to-depth transfer here.
        // Multiple draws in one pass can share its pre-pass snapshot.
        if (desc?.format !== R16_UNORM) continue;
        const key = this.storageKey(desc, R16_COLOR);
        if (!prepared) prepared = new Set();
        if (!prepared.has(key)) {
          // Prefer the authoritative render output. For a CPU source the
          // standard upload path performs the original NVN deswizzle first.
          const src = this.store.get(key) || this.textureFor(device, bound.handle,
            bound.serial, bindingViewDimension(b.wgslType));
          if (src) {
            this.depthCopies.encode(device, encoder, src.tex);
            prepared.add(key);
          }
        }
      }
    }
  }

  sampledDepth(desc, dimension) {
    if (!desc) return null;
    let entry = this.store.get(this.depthKey(desc, 1));
    // For a normalized color producer, read the depth copy encoded before
    // the pass rather than binding its floating point view to a depth slot.
    if (desc.format === R16_UNORM) {
      const src = this.store.get(this.storageKey(desc, R16_COLOR));
      entry = src && this.depthCopies.entries.get(src.tex);
    }
    // Record producer availability and the conversion path separately.
    // Format and dimensions are sufficient for bounded diagnostics. Avoid
    // retaining a reference to every descriptor from the live ring.
    // Log the source descriptor at most once per shape for the first 8 cases.
    const id = [desc.format, desc.width, desc.height, desc.depth, !!entry].join('/');
    if (!this.depthNotes) this.depthNotes = new Set();
    if (this.depthNotes.size < 8 && !this.depthNotes.has(id)) {
      this.depthNotes.add(id);
      this.push('[depth-sample] storage_va=0x' + desc.guest.toString(16) +
                ' format=0x' + desc.format.toString(16) + ' shape=' + id +
                ' depthCopy=' + Number(desc.format === R16_UNORM && !!entry));
    }
    // Do not synthesize a blank attachment for a missing render producer.
    // Let the existing upload path account for a CPU-only descriptor.
    if (!entry) return null;
    // Count genuine attachment reads separately from conversion passes.
    // Several consumers can share one conversion within a single pass.
    if (desc.format !== R16_UNORM) this.depthReads = (this.depthReads || 0) + 1;
    return this.sampledView(entry, desc, dimension);
  }

  /* Depth/stencil attachment for a render-target descriptor. */
  depthTexture(device, serial, sampleCount) {
    const desc = this.textureDesc(0, serial);
    if (!desc) { this.rtFail = (this.rtFail || 0) + 1; return null; }
    const dfmt = depthFormat(desc.format);
    if (!dfmt) { this.rtWhy = this.rtWhy || {}; this.rtWhy['dfmt' + desc.format.toString(16)] =
                   (this.rtWhy['dfmt' + desc.format.toString(16)] || 0) + 1;
                 this.rtFail = (this.rtFail || 0) + 1; return null; }
    const sc = sampleCount > 1 ? 4 : 1;
    const key = this.depthKey(desc, sc);
    let entry = this.store.get(key);
    try {
      if (!entry) {
        // Allocate all array layers and mip levels. A render pass selects
        // exactly one subresource and must leave the other layers intact.
        const extent = textureExtent(desc);
        if (!extent || extent.dimension !== '2d') throw new Error('unsupported depth extent');
        const tex = device.createTexture({
          size: extent.size, format: dfmt, sampleCount: sc,
          mipLevelCount: Math.max(1, desc.levels || 1),
          usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING,
        });
        entry = { tex, format: dfmt, width: desc.width, height: desc.height, rt: true, depth: true };
        this.store.set(key, entry);
        this.rtCreated = (this.rtCreated || 0) + 1;
      }
      // Use the selected mip size for the viewport of a depth-only pass.
      // Keep the canonical storage dimensions intact for subsequent sampling.
      const level = desc.view?.baseLevel || 0;
      return { ...entry, view: this.attachmentView(entry, serial),
        width: Math.max(1, entry.width >> level), height: Math.max(1, entry.height >> level) };
    } catch (e) {
      this.rtFail = (this.rtFail || 0) + 1;
      if (!this.depthFailed) {
        this.depthFailed = true;
        this.push('[depth-target] serial_u32=' + serial + ' error=' + String(e).slice(0, 160));
      }
      return null;
    }
  }

  noteMissing(prog) {
    if (!this.missing) this.missing = new Set();
    const p = this.programs.get(prog);
    const man = this.getManifest();
    {
      // Classify at the current shader readiness so late registration is not
      // retroactively attributed to an earlier missing stage.
      const st = p && p.stages;
      const miss = !st ? 'unregistered' :
        !st.vs || !st.ps ? 'incomplete' :
        !(man && man.shaders && man.shaders[st.vs] && man.shaders[st.ps]) ? 'uncached' :
        !this.compiled.has(st.vs) || !this.compiled.has(st.ps) ? 'uncompiled' : 'unpaired';
      this.programMisses[miss] = (this.programMisses[miss] || 0) + 1;
    }
    /* Bounded diagnosis: why does this program have no pipeline at all? */
    this.npN = (this.npN || 0) + 1;
    if (this.npN <= 6) {
      const base = this.pipelines.get(prog);
      const st = p && p.stages
        ? Object.entries(p.stages).map(([s, k]) => s + '=' + String(k).slice(0, 8) +
            (this.compiled.has(k) ? '(ok)' : '(noc)')).join(',')
        : 'none';
      this.push('nvn-replay: noProgram prog=0x' + (prog >>> 0).toString(16) +
                ' base=' + (base ? (base.error ? 'error' : 'pipe') : 'none') +
                ' stages=[' + st + ']');
    }
    if (!p || !p.stages) return;
    for (const [stage, key] of Object.entries(p.stages)) {
      if (!key || this.compiled.has(key) || this.missing.has(key)) continue;
      if (man && man.shaders && man.shaders[key]) continue;
      this.missing.add(key);
      this.push('nvn-replay: missing shader variant ' + key.slice(0, 16) +
                ' (' + stage + ', prog 0x' + (prog >>> 0).toString(16) +
                ') — skipping draw');
    }
  }

  sampleCountFor(p) {
    const serial = (p.rtsnap && p.rtsnap.find((x) => x)) || p.depthsnap;
    if (!serial) return 1;
    const desc = this.textureDesc(0, serial);
    return desc && desc.samples > 1 ? 4 : 1;
  }

  depthFormatFor(p) {
    if (!p.depthsnap) return null;
    const desc = this.textureDesc(0, p.depthsnap);
    return desc ? depthFormat(desc.format) : null;
  }

  /* Format of the first render target this packet draws into; the canvas
     format when it draws straight to the swapchain. */
  targetFormat(p) {
    return this.targetFormats(p).find(Boolean)||this.getGpu().format;
  }

  /* One entry per color slot: the serial, or null when the slot is empty or
     aliases a storage already used by an earlier slot.  WebGPU cannot bind the
     same texture twice in one pass, so the render pass and the pipeline's
     color targets must agree on this shape (null slots discard writes). */
  targetSlots(serials) {
    let last = serials.length - 1;
    while (last >= 0 && !serials[last]) last--;
    const out = [], seen = new Set();
    for (const serial of serials.slice(0, last + 1)) {
      if (!serial) { out.push(null); continue; }
      const desc = this.textureDesc(0, serial);
      const fb = desc && formatBinding(desc.format);
      let key = desc && fb ? this.storageKey(desc, fb.wgsl) : null;
      if (key) {
        // Views of different mip/layer subresources of one allocation are
        // distinct attachments (e.g. six array layers for a cube face pass).
        const v = desc.view || {};
        key += ':' + (v.baseLevel || 0) + ':' + (v.minLayer || 0) + ':' +
               Math.max(1, v.levels || 1) + ':' + (v.layers || 1);
      }
      if (key && seen.has(key)) { out.push(null); continue; }
      if (key) seen.add(key);
      out.push(serial);
    }
    return out;
  }

  targetFormats(p) {
    const slots = this.targetSlots(p.rtsnap || []);
    if (!slots.length) return p.depthsnap ? [] : [this.getGpu().format];
    return slots.map(serial=>{
      if(!serial)return null;
      const desc=this.textureDesc(0,serial),fb=desc&&this.bindingFor(desc);
      // The pipeline writes block words. Later reads use the BC4 volume.
      if (isBc4BlockTarget(desc, this.getGpu().device)) return BC4_BLOCK_FORMAT;
      return fb&&!fb.block?fb.wgsl:this.getGpu().format;
    });
  }

  buildVertexState(code, pkt) {
    const declared = parseVertexLayout(code);
    const shaderAttrs = (declared && declared.attributes) || [];
    const captured = new Map();
    for (let i = 0; i < pkt.va.length; i++) {
      const w = pkt.va[i] >>> 0;
      const fmt = w & 0xff;
      const m = VERTEX_FMT[fmt];
      if (!m) continue;
      const stream = (w >>> 27) & 0x1f;
      if (stream > 15) continue;
      captured.set(i, { format: m[0], bytes: m[1], conversion: m[2],
                        offset: (w >>> 8) & 0x7ffff, stream });
    }
    const attrs = [];
    if (shaderAttrs.length) {
      for (const a of shaderAttrs) {
        const c = captured.get(a.shaderLocation);
        attrs.push(c ? { shaderLocation: a.shaderLocation, offset: c.offset,
                         format: c.format, bytes: c.bytes, stream: c.stream, conversion: c.conversion }
                     : { shaderLocation: a.shaderLocation, offset: a.offset,
                         format: a.format, bytes: vertexFormatBytes(a.format), stream: 0, guessed: true });
      }
    } else {
      for (const [loc, c] of captured)
        attrs.push({ shaderLocation: loc, offset: c.offset, format: c.format,
                     bytes: c.bytes, stream: c.stream, conversion: c.conversion });
    }
    if (!attrs.length) return []; // vertex_index-only shaders need no vertex buffers

    const streams = new Map();
    for (const a of attrs) {
      let list = streams.get(a.stream);
      if (!list) streams.set(a.stream, list = []);
      list.push(a);
    }
    const buffers = [];
    for (const [slot, list] of [...streams].sort((x, y) => x[0] - y[0])) {
      const vs = Number(pkt.vs[slot] || 0);
      const stride = vs % 4294967296;
      const divisor = Math.floor(vs / 4294967296);
      const need = Math.max(...list.map((a) => a.offset + a.bytes));
      let arrayStride = stride >>> 0;
      if (!arrayStride || arrayStride < need) arrayStride = align4(need);
      const sourceStride=arrayStride,conversions=[];
      if(list.some(a=>a.conversion||(a.offset%4)!==0))arrayStride=align4(arrayStride);
      const attributes=list.map(a=>{
        let offset=a.offset;
        /* WebGPU requires attribute offsets to be multiples of 4; NVN packs
           them arbitrarily.  Relocate such attributes into the appended
           per-vertex area (byte-exact copy) so the layout validates. */
        let conversion=a.conversion;
        if(!conversion && (a.offset%4)!==0 && (a.bytes|0)>0) conversion='copy';
        if(conversion) {
          const add=conversion==='snorm1010102'?16:align4(a.bytes||4);
          offset=arrayStride;arrayStride+=add;
          conversions.push({kind:conversion,offset:a.offset,outputOffset:offset,bytes:a.bytes||4});
        }
        return {shaderLocation:a.shaderLocation,offset,format:a.format};
      });
      buffers.push({
        slot, arrayStride,
        stepMode: divisor ? 'instance' : 'vertex',
        attributes,
        ...(conversions.length?{sourceStride,sourceNeed:need,conversions}:{}),
      });
    }
    /* WebGPU allows at most eight vertex buffer layout entries.  NVN titles
       can bind more streams; instance-step streams with the same stride carry
       one record per instance, so two of them can be interleaved into one
       buffer without changing what any attribute reads. */
    if (buffers.length > 8) {
      let out = buffers;
      while (out.length > 8) {
        let ai = -1, bi = -1;
        for (let i = 0; i < out.length && ai < 0; i++) {
          if (out[i].stepMode !== 'instance' || out[i].conversions) continue;
          for (let j = i + 1; j < out.length; j++) {
            if (out[j].stepMode !== 'instance' || out[j].conversions) continue;
            if (out[j].arrayStride !== out[i].arrayStride) continue;
            ai = i; bi = j; break;
          }
        }
        if (ai < 0) break;
        const a = out[ai], b = out[bi], stride = a.arrayStride;
        const attributesMerged = a.attributes.map((x) => ({ ...x }))
          .concat(b.attributes.map((x) => ({ ...x, offset: x.offset + stride })));
        out = out.filter((_, k) => k !== ai && k !== bi);
        out.push({ slot: a.slot, arrayStride: stride * 2, stepMode: 'instance',
                   merge: [a, b], attributes: attributesMerged });
      }
      this.mergedVertexStreams = (this.mergedVertexStreams || 0) + (buffers.length - out.length);
      return out;
    }
    return buffers;
  }

  layoutSignature(prog, buffers, topology) {
    let s = prog.toString(16) + '|' + topology;
    for (const b of buffers) {
      s += '|' + b.slot + ':' + b.arrayStride + ':' + b.stepMode;
      if(b.conversions)s+=':packed'+b.sourceStride+':'+JSON.stringify(b.conversions);
      for (const a of b.attributes)
        s += ',' + a.shaderLocation + '@' + a.offset + '.' + a.format;
      if(b.merge)s+=':merge'+b.merge.map((m)=>m.slot).join('-');
    }
    return s;
  }

  /* Blend state bound through nvnCommandBufferBindColorState/BindBlendState.
     `en` is a per-target enable mask; the factors/equations are shared. */
  blendFor(pkt) {
    const en = (pkt.colorState >>> 0) & 0xff;
    if (!en) return null;
    const has = Array.isArray(pkt.blendStates) && pkt.blendStates.some((w) => w);
    if (!has && !pkt.blendState) return null;
    const states = [];
    for (let i = 0; i < 8; i++) {
      const b = Number((pkt.blendStates && pkt.blendStates[i]) || pkt.blendState || 0);
      if (!(en & (1 << i))) { states.push(null); continue; }
      const bit = (off, mask) => Math.floor(b / Math.pow(2, off)) & mask;
      const src = NVN_BLEND[bit(3, 0x7f)], dst = NVN_BLEND[bit(10, 0x7f)];
      const srcA = NVN_BLEND[bit(17, 0x7f)], dstA = NVN_BLEND[bit(24, 0x7f)];
      const op = NVN_BLEND_OP[bit(31, 7)] || 'add';
      const opA = NVN_BLEND_OP[bit(34, 7)] || 'add';
      if (!src || !dst || !srcA || !dstA) return null;
      states.push({ src, dst, srcA, dstA, op, opA });
    }
    return { en, states };
  }

  depthFor(pkt) {
    const format = this.depthFormatFor(pkt);
    if (!format) return undefined;
    // An unbound state from an older producer keeps its existing behavior.
    // A disabled test still needs a format matching the pass attachment.
    const bits = pkt.depthState;
    if (bits === undefined) return { format, compare: 'less', write: true };
    if (!(bits & 1)) return { format, compare: 'always', write: false };
    const compare = DEPTH_COMPARE[(bits >>> 2) & 15];
    if (!compare && !this.invalidDepthLogged) {
      this.invalidDepthLogged = true;
      this.push('[depth-state] unknown descriptor_u32=' + bits + ' fallback=less');
    }
    return { format, compare: compare || 'less', write: !!(bits & 2) };
  }

  // Depth clears are independent commands. Execute them even if a draw
  // before or after the clear lacks a shader. Do not touch color or stencil.
  clearColorAttachment(device, enc, packet, touched) {
    const cc = packet.colorClear;
    const serial = (packet.rtsnap || [])[cc.index | 0];
    if (!serial || !this.targetTexture(device, serial)) { this.skip('colorClearTarget'); return; }
    const t = this.targetTexture(device, serial);
    const view = t.loadBlocks ? t.view : this.attachmentView(t, serial);
    const c = cc.color || [0, 0, 0, 1];
    const mask = cc.mask >>> 0;
    if (!(mask & 0xf)) return;
    enc.beginRenderPass({ colorAttachments: [{
      view, clearValue: { r: c[0], g: c[1], b: c[2], a: c[3] },
      loadOp: 'clear', storeOp: 'store' }] }).end();
    touched.set(view, serial);
    this.colorClears = (this.colorClears || 0) + 1;
    if (this.colorClears <= 8)
      this.push('[color-clear] serial_u32=' + serial + ' index_u32=' + (cc.index | 0) +
                ' mask_u32=' + mask + ' rgba=' + c.join(','));
  }

  clearDepth(device, enc, packet, touched) {
    const target = this.depthTexture(device, packet.depthsnap, this.sampleCountFor(packet));
    if (!target) { this.skip('depthClearTarget'); return; }
    // WebGPU validates the normalized range. Invalid guest data must not
    // invalidate the rest of this submission or mark the view initialized.
    const value = packet.depthClear;
    if (!(value >= 0 && value <= 1)) { this.skip('depthClearValue'); return; }
    enc.beginRenderPass({ colorAttachments: [], depthStencilAttachment: {
      view: target.view, depthLoadOp: 'clear', depthStoreOp: 'store', depthClearValue: value,
    } }).end();
    touched.set(target.view, packet.depthsnap);
    if (++this.depthClears <= 4)
      this.push('[depth-clear] serial_u32=' + packet.depthsnap + ' value_f32=' + value);
  }

  // Resolve hits synchronously. Only new layouts need to wait for WebGPU,
  // and the caller must know the exact deferral boundary before yielding.
  pipelineFor(pkt, budget) {
    const base = this.pipelines.get(pkt.prog);
    if (!base || !base.vs || !base.ps) {
      if (this.frames > 300) this.lateNoProg = (this.lateNoProg || 0) + 1;
      this.noteMissing(pkt.prog);
      this.skip('noProgram');
      return null;
    }
    const vsCode = this.compiled.get(base.vs);
    const psCode = this.compiled.get(base.ps);
    if (!vsCode || !psCode) { this.skip('noCode'); return null; }
    const topology = TOPOLOGY[pkt.prim] || 'triangle-list';
    const buffers = this.buildVertexState(vsCode.code, pkt);
    if (!buffers) { this.skip('noVertexState'); return null; }
    /* The fragment target format and the presence of a depth attachment are
       part of the pipeline identity. */
    const tfmt = this.targetFormat(pkt);
    const colorFormats=this.targetFormats(pkt);
    // Depth compare and writes are immutable WebGPU pipeline properties.
    const depth = this.depthFor(pkt);
    const dkey = depth ? depth.format + ':' + depth.compare + ':' + Number(depth.write) : '-';
    const sc = this.sampleCountFor(pkt);
    const blend = this.blendFor(pkt);
    const bkey = blend
      ? (blend.en + ':' + blend.states.map((s) => s ? (s.src + ',' + s.dst + ',' +
          s.srcA + ',' + s.dstA + ',' + s.op + ',' + s.opA) : '-').join(';'))
      : '-';
    const colorCount = colorFormats.length;
    /* Indexed strip draws require the pipeline's strip index format to match
       the index buffer; WebGPU rejects the default (undefined). */
    const strip = topology.includes('strip');
    const stripIndexFormat = strip && pkt.indexed
      ? ((INDEX_BYTES[pkt.itype] || 2) === 4 ? 'uint32' : 'uint16') : undefined;
    const sig = base.vs+':'+base.ps+'|'+this.layoutSignature(pkt.prog, buffers, topology) + ':' + tfmt + '|' + dkey +
                '|s' + sc + '|b' + bkey + '|c' + colorFormats.join(',') +
                (stripIndexFormat ? '|si' + stripIndexFormat : '');
    const cached = this.pipeCache.get(sig);
    if (cached) {
      if (cached.error) { this.skip('pipelineError'); return null; }
      return cached;
    }
    // Charge a layout once even when a whole pass uses it before the first
    // compilation finishes. Keep pending work local to this submission.
    if (budget) {
      budget.pending ??= new Map();
      if (budget.pending.has(sig)) return budget.pending.get(sig);
      if (budget.left <= 0) {
        budget.blocked = true;
        this.skip('pipelineBudget');
        return null;
      }
      budget.left--;
    }
    const compile = async () => {
      let entry;
      const gpu = this.getGpu();
      try {
        const r = await createPipeline(gpu.device,
          { code: vsCode.code, label: 'vs:' + base.vs.slice(0, 8) },
          { code: psCode.code, label: 'ps:' + base.ps.slice(0, 8) },
          { format: tfmt, topology, vertexBuffers: buffers, sampleCount: sc,
            stripIndexFormat,
            depth,
            colorCount, colorFormats, blend });
        if(r.interpolationAdjusted)this.interpolationLinks++;
        if(new Set(colorFormats.filter(Boolean)).size>1)this.mixedTargetPipelines++;
        entry = { pipeline: r.pipeline, shift: r.shift, vsBindings: r.vsBindings,
                  psBindings: r.psBindings, vs: base.vs, ps: base.ps, base, buffers, topology };
      } catch (e) {
        entry = { error: String((e && e.message) || e) };
        if (this.pipelineErrors.length < 8 && !this.pipelineErrors.includes(entry.error)) {
          this.pipelineErrors.push(entry.error);
          this.push('nvn-replay: pipeline error: ' + entry.error.slice(0, 1000));
          this.push('[pipeline-state] ' + JSON.stringify({
            prog: pkt.prog, vs: base.vs, ps: base.ps,
            va: Array.from(pkt.va || []).slice(0, 16),
            streams: Array.from(pkt.vs || []).slice(0, 16), buffers,
          }));
        }
        this.skip('pipelineError');
      }
      // Failed layouts share the same bound as valid entries. A bad shader
      // must not keep an unbounded number of descriptors alive.
      this.pipeCache.set(sig, entry);
      if (this.pipeCache.size > 256) this.pipeCache.delete(this.pipeCache.keys().next().value);
      return entry.error ? null : entry;
    };
    const request = compile();
    if (budget) budget.pending.set(sig, request);
    return request;
  }

  computePipelineFor(pkt, budget) {
    const p = this.programs.get(pkt.prog);
    const key = p && p.stages && p.stages.cs;
    if (!key) { this.skip('noComputeProgram'); return null; }
    const code = this.compiled.get(key);
    if (!code) { this.skip('noComputeCode'); return null; }
    let codeText = code.code;
    let merged = null;
    if (/cp_s3_/.test(codeText) && /cp_s11_/.test(codeText) && /cp_s0_/.test(codeText)) {
      const sbuf = new Map((pkt.sbuf || []).map((x) => [x.idx, x]));
      const seg = (idx, fallback) => {
        const s = sbuf.get(idx);
        const bytes = s && s.size ? s.size : fallback;
        return { idx, addr: s ? s.addr : 0, size: bytes,
                 elems: Math.max(1, Math.ceil(bytes / 4)) };
      };
      const p0 = seg(0, 48), p3 = seg(3, 16384), p11 = seg(11, 16384);
      const has12 = /cp_s12_/.test(codeText);
      const p12 = has12 ? seg(12, 16384) : null;
      const b3 = p0.elems, b11 = b3 + p3.elems;
      const b12 = has12 ? b11 + p11.elems : undefined;
      merged = { parts: [
        { idx: 0, addr: p0.addr, off: 0, size: p0.size },
        { idx: 3, addr: p3.addr, off: b3 * 4, size: p3.size },
        { idx: 11, addr: p11.addr, off: b11 * 4, size: p11.size },
      ] };
      if (has12) merged.parts.push({ idx: 12, addr: p12.addr, off: b12 * 4, size: p12.size });
      codeText = mergeComputeCode(codeText, b3, b11, b12);
    }
    const sig = 'compute:' + key + ':' + (merged ? merged.parts.map((p) => p.off).join(',') : 'raw');
    const cached = this.pipeCache.get(sig);
    if (cached) {
      if (cached.error) { this.skip('pipelineError'); return null; }
      if (cached instanceof Promise) return cached;
      return cached;
    }
    if (budget) {
      budget.pending ??= new Map();
      if (budget.pending.has(sig)) return budget.pending.get(sig);
      if (budget.left <= 0) { budget.blocked = true; this.skip('pipelineBudget'); return null; }
      budget.left--;
    }
    const compile = async () => {
      let entry;
      try {
        const r = await createComputePipeline(this.getGpu().device,
          { code: codeText, label: 'cs:' + key.slice(0, 8) });
        let sbufSlots = null;
        try {
          const m = this.getManifest();
          const e = m && m.shaders && m.shaders[key];
          if (e && e.res) {
            const res = await (await fetch('/build/shader-cache/' + e.res)).json();
            sbufSlots = new Map((res.sbufs || []).map((x) => [x.binding, x.slot]));
          }
        } catch (e) { /* fall through with no storage slot map */ }
        entry = { pipeline: r.pipeline, bgl: r.bgl, computeBindings: r.computeBindings,
                  shift: 0, cs: key, sbufSlots, merged };
      } catch (e) {
        entry = { error: String((e && e.message) || e) };
        this.pipelineErrors ??= [];
        if (this.pipelineErrors.length < 8) {
          this.pipelineErrors.push(entry.error);
          this.push('nvn-replay: compute pipeline error: ' + entry.error.slice(0, 800));
        }
        this.skip('pipelineError');
      }
      this.pipeCache.set(sig, entry);
      return entry;
    };
    const request = compile();
    if (budget) budget.pending.set(sig, request);
    return request;
  }

  async dispatchCompute(device, pipe, pkt, cache) {
    const storage = [];
    const bg = this.bindGroup(device, pipe, pkt, cache, new Map(), storage);
    if (!bg) return;
    const g = pkt.groups || [1, 1, 1];
    const enc = device.createCommandEncoder();
    const pass = enc.beginComputePass();
    pass.setPipeline(pipe.pipeline);
    pass.setBindGroup(0, bg);
    pass.dispatchWorkgroups(Math.max(0, g[0] | 0), Math.max(0, g[1] | 0), Math.max(0, g[2] | 0));
    pass.end();
    device.queue.submit([enc.finish()]);
    if (storage.length) {
      const heap = this.getModule().HEAPU8;
      let total = 0;
      for (const s of storage) { s.len = Math.max(4, Math.ceil(s.size / 4) * 4); s.off = total; total += s.len; }
      const rb = device.createBuffer({ size: total,
        usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      const e2 = device.createCommandEncoder();
      for (const s of storage) e2.copyBufferToBuffer(s.buf, 0, rb, s.off, s.len);
      device.queue.submit([e2.finish()]);
      try {
        await rb.mapAsync(GPUMapMode.READ);
        const src = new Uint8Array(rb.getMappedRange());
        for (const s of storage) {
          if (heap) for (const p of (s.parts || [])) {
            if (!p.addr) continue;
            const host = this.hostOffset(p.addr);
            if (host >= 0) {
              const n = Math.min(p.size, heap.length - host, s.len - p.off);
              if (n > 0) heap.set(src.subarray(s.off + p.off, s.off + p.off + n), host);
            }
          }
          try { s.buf.destroy(); } catch (e) {}
        }
        rb.unmap();
      } catch (e) {
        this.computeReadbackError = (this.computeReadbackError || 0) + 1;
      }
      rb.destroy();
    }
    this.computes.drawn++;
  }

  /* ---------- samplers ---------- */

  /* The sampler id is the high 20 bits of the combined texture handle the
     draw bound for the texture this sampler is paired with (the manifest's
     `samplers` map links the two by old binding). */
  samplerFor(device, pipe, pkt, b) {
    const cmp = /comparison/.test(b.wgslType || '');
    let sid = 0;
    const paired = this.planFor(pipe).find((x) => x.stage === b.stage && x.old === b.old &&
                                               x.space !== 'uniform' && x.space !== 'sampler');
    if (paired) {
      const ord = this.textureOrdinal(pipe, paired);
      const bound = ord >= 0 ? pkt.tex.find((t) => t.stage === b.stage && t.idx === ord) : null;
      if (bound) sid = Math.floor(bound.handle / 1048576);
    }
    const key = (cmp ? 'c' : 'f') + sid;
    let s = this.smpCache.get(key);
    if (s) return s;
    const st = this.samplerState(sid);
    const wrap = (m) => m === 1 ? 'repeat' : m === 6 ? 'mirror-repeat' : 'clamp-to-edge';
    const desc = {
      addressModeU: wrap(st.ws), addressModeV: wrap(st.wt), addressModeW: wrap(st.wr),
      magFilter: st.magf ? 'linear' : 'nearest',
      minFilter: (st.minf & 1) ? 'linear' : 'nearest',
      mipmapFilter: (st.minf >= 4) ? 'linear' : 'nearest',
    };
    if (Number.isFinite(st.lodMin) && st.lodMin > -1000) desc.lodMinClamp = st.lodMin;
    if (Number.isFinite(st.lodMax) && st.lodMax < 1000) desc.lodMaxClamp = st.lodMax;
    if (st.aniso > 1) desc.maxAnisotropy = Math.min(16, st.aniso);
    if (cmp || st.cmp) {
      const fn = ['never', 'never', 'less', 'equal', 'less-equal', 'greater',
                  'not-equal', 'greater-equal', 'always'][st.cmpfn & 15] || 'less';
      desc.compare = fn;
    }
    let actualDescriptor = desc;
    try {
      s = device.createSampler(desc);
    } catch (e) {
      actualDescriptor = { magFilter: 'linear', minFilter: 'linear' };
      s = device.createSampler(actualDescriptor);
    }
    this.samplerDescriptors.set(s,{min:actualDescriptor.lodMinClamp ?? 0,
      max:actualDescriptor.lodMaxClamp ?? 32,aniso:actualDescriptor.maxAnisotropy ?? 1,
      compare:actualDescriptor.compare,sid,nvnMinFilter:st.minf,
      minFilter:actualDescriptor.minFilter,magFilter:actualDescriptor.magFilter,
      mipmapFilter:actualDescriptor.mipmapFilter});
    this.smpCache.set(key, s);
    return s;
  }

  /* Sampler pool parameters (defaults when the id was never registered). */
  samplerState(sid) {
    const fallback = { minf: 1, magf: 1, ws: 0, wt: 0, wr: 0, cmp: 0, cmpfn: 2,
                       lodMin: 0, lodMax: 0, aniso: 1 };
    const m = this.getModule();
    if (!sid || !m || typeof m._nx_nvn_smp_desc !== 'function') return fallback;
    const ok = m._nx_nvn_smp_desc(sid);
    const addr = Number(m._nx_nvn_smp_scratch()) >>> 0;
    if (!ok || !addr) return fallback;
    const u = new Uint32Array(m.HEAPU8.buffer, addr, 16);
    const f = new Float32Array(u.buffer, u.byteOffset, 16);
    return { minf: u[0], magf: u[1], ws: u[2], wt: u[3], wr: u[4],
             cmp: u[5], cmpfn: u[6], lodMin: f[8], lodMax: f[9], aniso: f[11] };
  }

  /* ---------- bind group ---------- */

  planFor(pipe) {
    if (pipe.plan) return pipe.plan;
    const man = this.getManifest();
    const out = [];
    const add = (bindings, key, stage, shift) => {
      const entry = man && man.shaders && man.shaders[key];
      const code = this.compiled?.get(key)?.code || '';
      const byNew = new Map(((entry && entry.resources) || []).map((r) => [r.binding, r]));
      const samplerOld = new Map();
      for (const [oldTex, newSamp] of Object.entries((entry && entry.samplers) || {}))
        samplerOld.set(Number(newSamp), Number(oldTex));
      for (const [b, info] of bindings) {
        const resource = byNew.get(b);
        let old = resource ? resource.old_binding : undefined;
        if (info.space === 'sampler' && (old === undefined || old >= 0x7fffffff))
          old = samplerOld.get(b);
        // c1 is the shader package's static constant segment, not a guest UBO.
        const c1 = entry && typeof entry.c1 === 'string' && entry.c1.length ? entry.c1 : undefined;
        out.push({ binding: b + shift, space: info.space, stage,
                   wgslType: info.wgslType, name: info.name,
                   lodSources: info.space === 'texture' ? explicitTextureLods(code,info.name,info.wgslType) : null,
                   sampledSamplers: info.space === 'texture' ? sampledTextureSamplers(code,info.name) : null,
                   layerSources: stage === 1 && info.space === 'texture' && /^texture_2d_array<f32>/.test(info.wgslType)
                     ? textureArrayLayerSources(this.compiled?.get(pipe.vs)?.code || '',code,info.name) : null,
                   supportLayout: info.name === 'support_buffer'
                     ? supportBufferLayout(this.compiled?.get(key)?.code || '', info.wgslType) : null,
                   cbufSlot: resource && resource.cbuf_slot,
                   c1, c1Key: c1 ? key : undefined,
                   textureSlot: resource && resource.texture_slot,
                   textureHandle: resource && resource.texture_handle,
                   textureCbufSlot: resource && resource.texture_cbuf_slot,
                   sbufSlot: info.space === 'storage' && pipe.sbufSlots ? pipe.sbufSlots.get(b) : undefined,
                   old: old === undefined ? -1 : (old >>> 0) });
      }
    };
    add(pipe.vsBindings || new Map(), pipe.vs, 0, 0);
    add(pipe.psBindings || new Map(), pipe.ps, 1, pipe.shift);
    if (pipe.computeBindings) add(pipe.computeBindings, pipe.cs, 5, 0);
    pipe.plan = out;
    return out;
  }

  uniformBufferKey(uniform,want) {
    return 'u:' + (uniform?.addr || 0) + ':' + want +
      (uniform?.snapshot ? ':inline:' + uniform.snapshot.version : '');
  }

  explicitMipLimit(device,pipe,pkt,b,desc,cache) {
    if (!b.lodSources?.length || !desc) return null;
    const plan=this.planFor(pipe),values=[];
    for (const source of b.lodSources) {
      let value=source.value, uniformSource;
      if (source.kind === 'uniform') {
        const uniform=plan.find((u)=>u.stage===b.stage && u.space==='uniform' && u.name===source.name);
        const slot=uniform?.cbufSlot;
        if (!Number.isInteger(slot)||slot<3||slot>16) return null;
        const bound=pkt.ub.find((u)=>u.stage===b.stage && u.idx===slot-3);
        if (!bound?.addr || source.offset+4>65536) return null;
        const want=Math.min(Math.max(16,bound.size||16),65536);
        const buffer=cache.get(this.uniformBufferKey(bound,want));
        const raw=buffer && this.uniformSnapshots.get(buffer);
        if (!raw) return null;
        uniformSource=this.uniformSources.get(buffer);
        // Read the bytes actually uploaded, including the known zero tail;
        // guest memory may already have changed or the buffer may be cached.
        const bytes=new Uint8Array(4);bytes.set(raw.subarray(source.offset,source.offset+4));
        value=new DataView(bytes.buffer).getFloat32(0,true);
      }
      const binding=plan.find((s)=>s.stage===b.stage && s.space==='sampler' && s.name===source.sampler);
      if (!binding) return null;
      const sampler=this.samplerFor(device,pipe,pkt,binding);
      const state=this.samplerDescriptors.get(sampler);
      if (!state || state.aniso>1 || state.compare) return null;
      values.push({value,min:state.min,max:state.max,source,uniformSource});
    }
    const levels=desc.view?.levels || Math.max(1,desc.levels||1)-(desc.view?.baseLevel||0);
    const count=sampledMipLimit(values,levels);
    return count ? {count,values} : null;
  }

  textureMipLimit(device,pipe,pkt,b,desc,cache) {
    const explicit=this.explicitMipLimit(device,pipe,pkt,b,desc,cache);
    if (explicit) return {...explicit,kind:'explicit'};
    if (!b.sampledSamplers?.length || !desc) return null;
    const plan=this.planFor(pipe),bounds=[];
    for (const name of b.sampledSamplers) {
      const binding=plan.find(s=>s.stage===b.stage && s.space==='sampler' && s.name===name);
      if (!binding) return null;
      const state=this.samplerDescriptors.get(this.samplerFor(device,pipe,pkt,binding));
      if (!state || state.aniso>1 || state.compare) return null;
      bounds.push({value:state.max,min:state.min,max:state.max,sampler:name});
    }
    const levels=desc.view?.levels || Math.max(1,desc.levels||1)-(desc.view?.baseLevel||0);
    const count=sampledMipLimit(bounds,levels);
    return count ? {count,kind:'sampler-clamp',bounds} : null;
  }

  textureLayerLimit(pipe,pkt,b,desc,cache) {
    if (!b.layerSources?.length || !desc) return null;
    const plan=this.planFor(pipe),values=[];
    for (const source of b.layerSources) {
      let value=source.value,uniformSource;
      if (source.kind==='uniform') {
        const binding=plan.find(u=>u.stage===source.stage && u.space==='uniform' && u.name===source.name);
        const slot=binding?.cbufSlot;if (!Number.isInteger(slot)||slot<3||slot>16) return null;
        const uniform=pkt.ub.find(u=>u.stage===source.stage && u.idx===slot-3);
        if (!uniform?.addr || source.offset+4>65536) return null;
        const want=Math.min(Math.max(16,uniform.size||16),65536);
        const buffer=cache.get(this.uniformBufferKey(uniform,want));
        const raw=buffer && this.uniformSnapshots.get(buffer);if (!raw) return null;
        const bytes=new Uint8Array(4);bytes.set(raw.subarray(source.offset,source.offset+4));
        value=new DataView(bytes.buffer).getFloat32(0,true);uniformSource=this.uniformSources.get(buffer);
      }
      // The accepted cast/round/clamp paths preserve these small integers.
      if (!Number.isInteger(value)||value<0||value>65535) return null;
      values.push({value,source,uniformSource});
    }
    const extent=textureExtent({...desc,target:desc.view?.target ?? desc.target});if (!extent) return null;
    const layers=desc.view?.layers || extent.size[2]-(desc.view?.minLayer||0);
    const max=Math.max(...values.map(v=>v.value));if (max>=layers) return null;
    return {count:max+1,values};
  }

  dummyTexture(device, space) {
    const dim=bindingViewDimension(space),type=bindingSampleType(space),key=space.replace(/\s/g,'');
    let d = this.dummies.get(key);
    if (d) return d;
    const depth=type==='depth',integer=type==='uint'||type==='sint';
    const dimension=dim==='1d'?'1d':dim==='3d'?'3d':'2d',layers=dim.startsWith('cube')?6:1;
    const format=depth?'depth32float':type==='uint'?'rgba32uint':type==='sint'?'rgba32sint':'rgba8unorm';
    const tex = device.createTexture({
      size:[1,1,layers],dimension,format,
      usage:GPUTextureUsage.TEXTURE_BINDING | (depth?0:GPUTextureUsage.COPY_DST),
    });
    if (!depth) {
      const data=integer?new Uint32Array(layers*4).fill(1):new Uint8Array(layers*4).fill(255);
      device.queue.writeTexture({texture:tex},data,{bytesPerRow:integer?16:4,rowsPerImage:1},[1,1,layers]);
    }
    d={tex,view:tex.createView({dimension:dim}),space};
    this.dummies.set(key,d);
    return d;
  }

  /* Reflected driver-table offsets identify NVN per-stage slots independently
     of resource binding order. Ranking is only for legacy manifests that do
     not yet carry a decoded texture_slot. */
  textureOrdinal(pipe, b) {
    if (Number.isInteger(b.textureSlot)) return b.textureSlot;
    if (!pipe.texOrd) {
      const map = new Map();
      const per = new Map();
      for (const x of this.planFor(pipe)) {
        if (x.space === 'uniform' || x.space === 'sampler' || x.space === 'storageTexture') continue;
        if (!per.has(x.stage)) per.set(x.stage, []);
        per.get(x.stage).push(x);
      }
      for (const [stage, list] of per) {
        list.sort((a, c) => a.old - c.old);
        list.forEach((x, i) => map.set(x.binding, i));
      }
      pipe.texOrd = map;
    }
    return pipe.texOrd.has(b.binding) ? pipe.texOrd.get(b.binding) : -1;
  }

  /* c1 holds the shader's own constant segment at offset zero in a zeroed
     buffer matching the declared uniform size. Keep it per device/shader. */
  c1Buffer(device, key, hex) {
    let byKey = this.c1Buffers.get(device);
    if (!byKey) { byKey = new Map(); this.c1Buffers.set(device, byKey); }
    let buf = byKey.get(key);
    if (buf) return buf;
    if (byKey.size >= 256) byKey.delete(byKey.keys().next().value);
    buf = device.createBuffer({ size: 65536, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true });
    const bytes = new Uint8Array(buf.getMappedRange());
    const count = Math.min(hex.length >> 1, bytes.length);
    for (let i = 0; i < count; i++) bytes[i] = parseInt(hex.substr(i * 2, 2), 16);
    buf.unmap();
    byKey.set(key, buf);
    return buf;
  }

  bindGroup(device, pipe, pkt, cache, snaps, storageOut) {
    const gpu = this.getGpu();
    const entries = [];
    const attachments = [...(pkt.rtsnap || []), pkt.depthsnap].filter(Boolean)
      .map((serial) => ({ serial, desc: this.textureDesc(0, serial) })).filter((a) => a.desc);
    const plan = this.planFor(pipe);
    // Uniform snapshots must be ready before resolving any dependent LOD.
    for (const b of [...plan.filter((b)=>b.space==='uniform'),...plan.filter((b)=>b.space!=='uniform')]) {
      if (b.space === 'uniform') {
        if (b.supportLayout) {
          this.uniforms.support++;
          const key = 'support:' + JSON.stringify(b.supportLayout);
          let buf = cache.get(key);
          if (!buf) {
            buf = device.createBuffer({ size: 65536, usage: GPUBufferUsage.UNIFORM, mappedAtCreation: true });
            fillSupportBuffer(buf.getMappedRange(), b.supportLayout);
            buf.unmap(); cache.set(key, buf);
          }
          entries.push({ binding: b.binding, resource: { buffer: buf } });
          continue;
        }
        // Maxwell c3..c16 are NVN user uniforms 0..13. The original SPIR-V
        // binding is allocated by the translator and is not an NVN index.
        const slot = b.cbufSlot;
        const idx = b.stage === 5 ? (Number.isInteger(slot) ? slot : -1)
          : (Number.isInteger(slot) && slot >= 3 && slot <= 16 ? slot - 3 : -1);
        const ub = idx >= 0 ? pkt.ub.find((u) => u.stage === b.stage && u.idx === idx) : null;
        const guest = ub ? ub.addr : 0;
        const useC1 = slot === 1 && b.c1;
        const status = slot === undefined ? 'unreflected' : useC1 ? 'c1' :
                       idx < 0 ? 'reserved' : guest ? 'bound' : 'unbound';
        this.uniforms[status]++;
        // Late shaders can miss bindings after the generic note budget is
        // exhausted. Keep a separate bounded sample by program and slot.
        if (this.traceWindow && status === 'unbound' && this.missingUniformNotes.size < 16) {
          const id = pkt.prog.toString(16) + ':' + b.stage + ':' + idx;
          if (!this.missingUniformNotes.has(id)) {
            this.missingUniformNotes.add(id);
            const indices = pkt.ub.filter(u => u.stage === b.stage && u.addr).map(u => u.idx);
            this.push('[uniform-miss] program_stage_index=' + id + ' available=' + indices.join(',') +
                      ' frame=' + pkt.frame + ' sequence=' + pkt.seq);
          }
        }
        const note = b.stage + ':' + b.binding + ':' + slot + ':' + status;
        if (this.uniformNotes.size < 32 && !this.uniformNotes.has(note)) {
          this.uniformNotes.add(note);
          this.push('nvn-replay: uniform stage=' + b.stage + ' binding=' + b.binding +
                    ' cbuf=' + (slot === undefined ? '?' : slot) + ' index=' + idx +
                    ' source=' + status + ' guest=0x' + guest.toString(16));
        }
        if (useC1) {
          entries.push({ binding: b.binding,
                         resource: { buffer: this.c1Buffer(device, b.c1Key, b.c1) } });
          continue;
        }
        const want = ub ? Math.min(Math.max(16, ub.size || 16), 65536) : 256;
        const key = this.uniformBufferKey(ub,want);
        let buf = cache.get(key);
        if (!buf && ub?.snapshot) {
          const raw=ub.snapshot.bytes.slice(0,want);
          buf=device.createBuffer({size:65536,usage:GPUBufferUsage.UNIFORM,mappedAtCreation:true});
          new Uint8Array(buf.getMappedRange()).set(raw);buf.unmap();
          this.uniformSnapshots.set(buf,raw);
          this.uniformSources.set(buf,{guest,version:ub.snapshot.version,kind:'inline',sequence:pkt.seq,length:raw.length});
        }
        if (!buf && guest) {
          buf = this.guestBuffer(device, guest, want,
                                 GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST, 65536,
                                 (buffer,raw,origin)=>{
                                   this.uniformSnapshots.set(buffer,raw);this.uniformSources.set(buffer,origin);
                                 });
        }
        if (!buf) {
          if (guest) this.uniforms.uploadFailed++;
          // Translated cbufs declare 4096 vec4s even for a short NVN range.
          // Allocate their full WebGPU binding size, but copy only the bound
          // guest range. Reserved/unreflected data remains counted above.
          buf = device.createBuffer({ size: 65536, usage: GPUBufferUsage.UNIFORM,
                                      mappedAtCreation: true });
          buf.unmap();
          this.uniformSnapshots.set(buf,new Uint8Array(0));
        }
        cache.set(key, buf);
        entries.push({ binding: b.binding, resource: { buffer: buf } });
      } else if (b.space === 'sampler') {
        entries.push({ binding: b.binding,
                       resource: this.samplerFor(device, pipe, pkt, b) });
      } else if (b.space === 'storage') {
        const idx = b.sbufSlot;
        if (idx === undefined) { this.skip('bindGroup'); return null; }
        const sb = (pkt.sbuf || []).find((x) => x.idx === idx);
        if (!sb || !sb.addr || !sb.size) {
          // The guest leaves some declared compute storage slots unbound.
          // WebGPU still requires a buffer for every statically used binding;
          // bind a shared zeroed scratch buffer so the rest of the dispatch runs.
          const key = 'sbzero:' + idx;
          let zbuf = cache && cache.get(key);
          if (!zbuf) {
            zbuf = device.createBuffer({ size: (1 << 20), usage: GPUBufferUsage.STORAGE });
            if (cache) cache.set(key, zbuf);
          }
          entries.push({ binding: b.binding, resource: { buffer: zbuf } });
          continue;
        }
        const useMerged = idx === 0 && pipe.merged;
        const key = 'sb:' + pkt.seq + ':' + idx + (useMerged ? 'm' : '');
        let e = cache && cache.get(key);
        if (!e) {
          const heap = this.getModule().HEAPU8;
          let size, parts;
          if (useMerged) {
            parts = pipe.merged.parts.map((p) => {
              const cur = (pkt.sbuf || []).find((x) => x.idx === p.idx);
              return { addr: cur && cur.addr ? cur.addr : (p.addr || 0), size: p.size, off: p.off };
            });
            const end = Math.max(...parts.map((p) => p.off + Math.ceil(p.size / 4) * 4));
            size = Math.max(4, end);
          } else {
            size = Math.max(4, Math.ceil(sb.size / 4) * 4);
            parts = [{ addr: sb.addr, size: sb.size, off: 0 }];
          }
          const buf = device.createBuffer({ size,
            usage: GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST,
            mappedAtCreation: true });
          const mapped = new Uint8Array(buf.getMappedRange());
          if (heap) for (const p of parts) {
            const host = p.addr ? this.hostOffset(p.addr) : -1;
            if (host >= 0) {
              const n = Math.min(p.size, heap.length - host, size - p.off);
              if (n > 0) mapped.set(heap.subarray(host, host + n), p.off);
            }
          }
          buf.unmap();
          e = { buf, parts, size };
          if (cache) cache.set(key, e);
        }
        if (storageOut && !storageOut.includes(e)) storageOut.push(e);
        entries.push({ binding: b.binding, resource: { buffer: e.buf } });
      } else if (b.space === 'storageTexture') {
        this.skip('storageTexture');
        return null;
      } else {
        let view = null;
        const ord = this.textureOrdinal(pipe, b);
        const bound = ord >= 0 ? pkt.tex.find((t) => t.stage === b.stage && t.idx === ord) : null;
        if (bound) {
          // Record the first real consumer of the extended table. A
          // reflected slot alone does not establish a live guest binding.
          if (ord >= 16 && !this.loggedHighTexture) {
            this.loggedHighTexture = true;
            this.push('[texture-slot] stage=' + b.stage + ' idx=' + ord +
                      ' serial=' + bound.serial + ' frame=' + pkt.frame);
          }
          const snapDesc = this.textureDesc(bound.handle, bound.serial);
          const snapFb = snapDesc && formatBinding(snapDesc.format);
          const snapKey = snapDesc && snapFb ? this.storageKey(snapDesc, snapFb.wgsl) : null;
          /* A pre-pass copy is bound when this texture is also an attachment of
             the current pass (see the snapshot block in render()). */
          const snap = snapKey && snaps ? snaps.get(snapKey) : null;
          // R16 depth consumers have their own pre-pass depth copy.
          // A color feedback view is not compatible with a comparison slot.
          if (snap && bindingSampleType(b.wgslType) !== 'depth') {
            view = snap.view;
          } else {
          const desc = this.textureDesc(bound.handle, bound.serial);
          const expected = /cube_array/.test(b.wgslType) ? 'cube-array' : /cube/.test(b.wgslType) ? 'cube' :
                           /3d/.test(b.wgslType) ? '3d' : /2d_array/.test(b.wgslType) ? '2d-array' :
                           /1d/.test(b.wgslType) ? '1d' : '2d';
          const aliases = desc && attachments.filter((a) => a.desc.guest === desc.guest);
          const lod = aliases?.length ? this.textureMipLimit(device,pipe,pkt,b,desc,cache) : null;
          const layer = aliases?.length ? this.textureLayerLimit(pipe,pkt,b,desc,cache) : null;
          // Reflected depth reads need the rendered allocation. Ordinary
          // float reads keep the independent color conversion path.
          const depth = bindingSampleType(b.wgslType) === 'depth'
            ? this.sampledDepth(desc, expected) : null;
          let sampledCopy = null;
          const normalized = desc?.format === RGBA16_UNORM;
          if (desc && bindingSampleType(b.wgslType) === 'float' && (normalized || depthFormat(desc.format))) {
            const key = normalized ? this.storageKey(desc, NORM16_COLOR) : this.depthKey(desc, 1);
            const srcEntry = this.store.get(key);
            const copy = srcEntry && this.floatCopies.get(srcEntry.tex);
            if (copy) sampledCopy = this.sampledView(copy, desc, expected, lod?.count, layer?.count);
          }
          // Never fall through to an unfilterable native normalized view.
          const t = depth || sampledCopy || (!normalized &&
            this.textureFor(device, bound.handle, bound.serial, expected,lod?.count,layer?.count));
          const extent = desc && textureExtent({ ...desc, target: desc.view?.target ?? desc.target });
          const actual = t?.viewDimension || extent?.viewDimension;
          if (aliases?.length && this.feedbackDiagnostics.length < 16) {
            const id = pipe.vs + ':' + pipe.ps + ':' + b.binding + ':' + desc.guest + ':' +
              (lod?.count || 'full') + ':layers' + (layer?.count || 'full') + ':' +
              aliases.map((a)=>(a.desc.view?.baseLevel||0)+'/'+(a.desc.view?.minLayer||0)).join(',');
            if (!this.feedbackDiagnostics.some((x) => x.id === id)) {
              const code = this.compiled?.get(b.stage ? pipe.ps : pipe.vs)?.code || '';
              const references = b.name ? (code.match(new RegExp('\\b' + b.name + '\\b', 'g')) || []).length : null;
              const samplers=plan.filter(s=>s.stage===b.stage && s.space==='sampler').map(s=>
                ({name:s.name,state:this.samplerDescriptors.get(this.samplerFor(device,pipe,pkt,s))}));
              const note = { id, program: pkt.prog, frame: pkt.frame, binding: b, references,samplers,
                bound, read: desc, attachments: aliases, explicitLod:lod?.kind==='explicit'?lod:null, mipLimit:lod, layerLimit:layer, sampledRange:t?.sampledRange };
              this.feedbackDiagnostics.push(note);
              this.push('[tex-feedback] ' + JSON.stringify(note));
            }
          }
          if (actual && actual !== expected && this.bindingDiagnostics.length < 8) {
            const note = { program: pkt.prog, vs: pipe.vs, ps: pipe.ps, binding: b, ordinal: ord,
              bound, desc, all: pkt.tex.map((t) => ({ ...t, desc: this.textureDesc(t.handle, t.serial) })) };
            const id = pipe.vs + ':' + pipe.ps + ':' + b.binding;
            if (!this.bindingDiagnostics.some((x) => x.id === id)) {
              this.bindingDiagnostics.push({ id, ...note });
              this.push('[tex-binding] ' + JSON.stringify(note));
            }
          }
          if (t) view = t.view;
          if (bindingSampleType(b.wgslType) === 'depth' && !depth && !sampledCopy &&
              !(desc && (depthFormat(desc.format) || desc.format === R16_UNORM))) {
            // A compute-only binding may request a depth array while the
            // bound descriptor is a non-depth placeholder; keep validation
            // valid with a zeroed depth dummy rather than a color view.
            view = this.dummyTexture(device, b.wgslType).view;
          }
          }
        } else {
          this.texUnbound = (this.texUnbound || 0) + 1;
          if (this.texUnbound === 1)
            this.push('nvn-replay: no texture bound for ' + (b.wgslType || 'texture') +
                      ' stage=' + b.stage + ' ord=' + ord + ' old=' + b.old);
        }
        if (!view) {
          this.textureDefaultsUsed=(this.textureDefaultsUsed||0)+1;
          view = this.dummyTexture(device, b.wgslType || 'texture_2d<f32>').view;
        }
        entries.push({ binding: b.binding, resource: view });
      }
    }
    try {
      return device.createBindGroup({ layout: pipe.pipeline.getBindGroupLayout(0), entries });
    } catch (e) {
      this.skip('bindGroup');
      if (this.reasons.bindGroup === 1)
        this.push('nvn-replay: bind group error: ' + String((e && e.message) || e).slice(0, 300));
      return null;
    }
  }

  /* ---------- batch ---------- */

  async render(packets, clear, scheduled = false, partial = false) {
    if (this.busy) return;
    const gpu = this.getGpu();
    if (!gpu || !packets.length) return;
    this.busy = true;
    const deferred = [];
    try {
      const device = gpu.device;
      this.drainCopies(device);
      this.drainWrites(device);
      this.refreshTextures(device);

      /* Direct calls can include the newest recording frame. Scheduled
         batches already exclude that tail, including on a partial drain. */
      const hasFrames = !scheduled && packets.some((p) => p.frame !== undefined);
      const maxFrame = hasFrames ? Math.max(...packets.map((p) => p.frame)) : 0;
      const ready = hasFrames ? packets.filter((p) => p.frame < maxFrame) : packets;
      const newest = hasFrames ? packets.filter((p) => p.frame === maxFrame) : [];
      if (!ready.length) {
        this.prependPending(newest);
        return;
      }

      const requests = [];
      const budget = { left: 8 };      /* new pipeline layouts per tick */
      // The worker has bounded the batch at a frame boundary. Truncating
      // here would discard the final passes of an oversized frame.
      for (let i = 0; i < ready.length; i++) {
        const p = ready[i];
        // Clear commands never consume compilation budget or require a
        // dummy shader. Preserve their order alongside successful draws.
        if (p.depthClear !== undefined || p.colorClear !== undefined) { requests.push({ p }); continue; }
        if (p.dispatch) {
          const cp = this.computePipelineFor(p, budget);
          if (budget.blocked) { deferred.push(...ready.slice(i)); break; }
          if (cp) requests.push({ p, pipe: cp, dispatch: true });
          continue;
        }
        const pipe = this.pipelineFor(p, budget);
        if (budget.blocked) {
          // Stop at the first deferred packet and retry the whole tail in
          // order; rendering later draws first would reorder the frame.
          deferred.push(...ready.slice(i));
          break;
        }
        if (pipe) requests.push({ p, pipe });
      }
      // Wait only for pending layouts. Cache hits in large frames should
      // not allocate a promise per packet. Resolve items in guest order,
      // keeping clear commands in place even when a compilation fails.
      const todo = [];
      for (const item of requests) {
        if (item.pipe instanceof Promise) item.pipe = await item.pipe;
        if (item.p.dispatch) { if (item.pipe && !item.pipe.error) todo.push(item); continue; }
        if (item.pipe || item.p.depthClear !== undefined || item.p.colorClear !== undefined) todo.push(item);
      }
      if (!todo.length) {
        this.prependPending(newest);
        return;
      }

      const cache = new Map();
      let enc = device.createCommandEncoder();
      const snapTextures = [];   /* feedback-copy textures, freed after submit */
      let lastTarget = null;
      let windowStorage = 0;
      const presentModule = this.getModule();
      const explicitPresent = typeof presentModule?._nx_nvn_present_storage_lo === 'function';

      /* Group by guest frame, then by render-target set inside the frame. */
      const byFrame = new Map();
      for (const item of todo) {
        const f = item.p.frame !== undefined ? item.p.frame : 0;
        if (!byFrame.has(f)) byFrame.set(f, []);
        byFrame.get(f).push(item);
      }
      for (const f of [...byFrame.keys()].sort((a, b) => a - b)) {
        const items = byFrame.get(f);
        // Canonical attachment views identify allocation + mip + layer.
        // Descriptor serials can change while a pass continues the same
        // image. Only the first use of each subresource gets an implicit clear.
        let touched = this.frameTouched.get(f);
        if (!touched) {
          touched = new Map();
          this.frameTouched.set(f, touched);
          while (this.frameTouched.size > 4)
            this.frameTouched.delete(this.frameTouched.keys().next().value);
        }
        const groups = [];
        const keyOf = p => ((p.rtsnap||[]).some(x=>x)||p.depthsnap
          ? (p.rtsnap||[]).join(',')+'|'+(p.depthsnap||0) : '');
        for (const item of items) {
          // Even consecutive clears of one attachment are independent
          // ordering barriers. A draw group cannot span either command.
          if (item.p.depthClear !== undefined) {
            groups.push({ clear: item.p });
            continue;
          }
          if (item.p.colorClear !== undefined) {
            groups.push({ colorClear: item.p });
            continue;
          }
          if (item.p.dispatch) {
            groups.push({ dispatch: item.p, pipe: item.pipe });
            continue;
          }
          const key = keyOf(item.p);
          const last = groups[groups.length - 1];
          if (last && last.key === key) last.items.push(item);
          else groups.push({ key, items: [item] });
        }
        let frameTarget = null;
        for (const g of groups) {
          if (g.dispatch) {
            device.queue.submit([enc.finish()]);
            await this.dispatchCompute(device, g.pipe, g.dispatch, cache);
            enc = device.createCommandEncoder();
            continue;
          }
          // Encode after prior groups finish writing, before either a
          // canvas pass or an offscreen pass starts reading the same data.
          if (g.clear) {
            this.clearDepth(device, enc, g.clear, touched);
            continue;
          }
          if (g.colorClear) {
            this.clearColorAttachment(device, enc, g.colorClear, touched);
            continue;
          }
          this.prepareFloatReads(device, enc, g.items);
          this.prepareDepthCopies(device, enc, g.items);
          if (!g.key) {
            const pass = enc.beginRenderPass({ colorAttachments: [{
              view: gpu.ctx.getCurrentTexture().createView(),
              clearValue: { r: clear[0], g: clear[1], b: clear[2], a: 1 },
              loadOp: 'clear', storeOp: 'store' }] });
            pass.setViewport(0, 0, gpu.canvasW, gpu.canvasH, 0, 1);
            for (const item of g.items) this.drawPacket(pass, item, device, cache, gpu);
            pass.end();
            continue;
          }
          const colors = [];
          let ok = true;
          const seenTex = new Map();
          const seenViews = new Map();
          const ds=g.items[0].p.depthsnap;
          const serials=g.items[0].p.rtsnap||[];
          const slots=this.targetSlots(serials);
          for (let si=0; si<slots.length; si++) {
            const serial=slots[si];
            if (!serial) {
              if (serials[si]) {
                this.aliasedColorSlots = (this.aliasedColorSlots || 0) + 1;
                if (!this.aliasedColorLogged) {
                  this.aliasedColorLogged = 1;
                  this.push('[alias] color serial ' + serials[si] +
                            ' aliases an earlier storage; duplicate slot kept as null');
                }
              }
              colors.push(null);
              continue;
            }
            const t = this.targetTexture(device, serial);
            if (!t) { ok = false; break; }
            // Block targets already select their physical mip and slice.
            // Their renderable view is always mip zero of a 2D allocation.
            let view = t.msaaView;
            if (!t.msaa) view = t.loadBlocks ? t.view : this.attachmentView(t, serial);
            if (seenViews.has(view)) {
              this.aliasedColorSlots = (this.aliasedColorSlots || 0) + 1;
              colors.push(null);
              continue;
            }
            seenViews.set(view, serial);
            seenTex.set(t, serial);
            const previous = touched.get(view);
            if (previous && previous !== serial) {
              // Keep an observable count of descriptor changes that used to
              // discard the previous pass. Limit output on repeated frames.
              this.aliasLoads = (this.aliasLoads || 0) + 1;
              if (this.aliasLoads <= 8)
                this.push('[attachment-load] from_u32=' + previous + ' to_u32=' + serial +
                          ' guest_frame_u32=' + f + ' format=' + t.format);
            }
            // A later MSAA pass may reload the multisampled attachment.
            // Resolving to the single-sample view alone does not preserve it.
            const att = { view, storeOp: 'store',
                          loadOp: previous || t.loadBlocks ? 'load' : 'clear',
                          clearValue: { r: clear[0], g: clear[1], b: clear[2], a: 1 } };
            if (t.msaa) att.resolveTarget = this.attachmentView(t, serial);
            if (t.tex.dimension === '3d') {
              const desc = this.textureDesc(0, serial);
              att.depthSlice = (desc && desc.view && desc.view.minLayer) || 0;
            }
            colors.push(att);
          }
          if (!ok || (!colors.length&&!ds)) { this.skip('renderTarget'); continue; }
          /* NVN may sample a texture while it is also a color attachment in the
             same pass; WebGPU forbids that usage pair.  Bind a pre-pass copy
             of the attachment's content instead of the live texture.  The copy
             captures the state when the pass begins, which is the useful
             approximation of NVN's aliasing. */
          let snaps = null;
          {
            const attachKeys = new Map();
            for (let si = 0; si < slots.length; si++) {
              const s = slots[si];
              if (!s) continue;
              const d = this.textureDesc(0, s), fb = d && formatBinding(d.format);
              // A block writer and its sampled volume are distinct resources
              // until the post-pass copy. No feedback snapshot is needed.
              if (d && fb && !fb.block) attachKeys.set(this.storageKey(d, fb.wgsl), s);
            }
            if (ds) {
              const d = this.textureDesc(0, ds), fb = d && formatBinding(d.format);
              if (d && fb) attachKeys.set(this.storageKey(d, fb.wgsl), ds);
            }
            for (const item of g.items) for (const tx of (item.p.tex || [])) {
              const d = this.textureDesc(tx.handle, tx.serial), fb = d && formatBinding(d.format);
              // The filtered normalized copy already snapshots the source
              // before this pass. A raw feedback view cannot be sampled.
              // Depth formats use prepareFloatReads' depth-to-float copy; a
              // color snapshot would bind an empty r16float target instead.
              if (!d || !fb || d.format === RGBA16_UNORM || depthFormat(d.format)) continue;
              const k = this.storageKey(d, fb.wgsl);
              if (!attachKeys.has(k) || (snaps && snaps.has(k))) continue;
              const attSerial = attachKeys.get(k);
              const live = this.targetTexture(device, attSerial);
              if (!live || !live.tex) continue;
              let snap;
              try {
                snap = device.createTexture({
                  size: [live.tex.width, live.tex.height, live.tex.depthOrArrayLayers],
                  dimension: live.tex.dimension,
                  format: fb.wgsl,
                  mipLevelCount: live.tex.mipLevelCount,
                  usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST,
                });
              } catch (e) { continue; }
              for (let lv = 0; lv < live.tex.mipLevelCount; lv++) {
                const w = Math.max(1, live.tex.width >> lv);
                const h = Math.max(1, live.tex.height >> lv);
                const d = live.tex.dimension === '3d'
                  ? Math.max(1, live.tex.depthOrArrayLayers >> lv)
                  : live.tex.depthOrArrayLayers;
                try {
                  enc.copyTextureToTexture({ texture: live.tex, mipLevel: lv },
                                           { texture: snap, mipLevel: lv },
                                           [w, h, d]);
                } catch (e) { /* view stays valid; content may be stale */ }
              }
              if (!snaps) snaps = new Map();
              snaps.set(k, { view: snap.createView(), width: live.width, height: live.height });
              snapTextures.push(snap);
              this.feedbackSnapshots = (this.feedbackSnapshots || 0) + 1;
              if ((this.feedbackLog = (this.feedbackLog || 0) + 1) <= 8)
                this.push('[fbpass] sampled serial ' + tx.serial + ' aliases attachment serial ' +
                          attSerial + '; bound pre-pass snapshot');
            }
          }
          let depth = null,dt=null;
          if (ds) {
            dt = this.depthTexture(device, ds, this.sampleCountFor(g.items[0].p));
            if (!dt) { this.skip('renderTarget'); continue; }
            // As with color, aliasing depth views preserve earlier writes.
            const first = !touched.has(dt.view);
            depth = { view: dt.view, depthStoreOp: 'store',
                      depthLoadOp: first ? 'clear' : 'load', depthClearValue: 1.0 };
          }
          // Encode transfers outside render passes, after validating all
          // attachments. Commands before this group may have modified a mip.
          for (const target of seenTex.keys()) target.loadBlocks?.(enc);
          const pass = enc.beginRenderPass({ colorAttachments: colors,
                                             depthStencilAttachment: depth || undefined });
          let t0=dt;
          if(colors.length){
            const firstSerial = g.items[0].p.rtsnap.find((x) => x);
            const baseTarget = this.targetTexture(device, firstSerial);
            const targetDesc = this.textureDesc(0, firstSerial);
            const level = targetDesc?.view?.baseLevel || 0;
            if (baseTarget.loadBlocks) {
              t0 = baseTarget;
            } else {
              const selected = this.sampledView(baseTarget, targetDesc, '2d');
              t0 = { ...selected, width: Math.max(1, baseTarget.width >> level),
                     height: Math.max(1, baseTarget.height >> level) };
            }
          }
          pass.setViewport(0, 0, t0.width, t0.height, 0, 1);
          const before = this.draws;
          for (const item of g.items) this.drawPacket(pass, item, device, cache, gpu, t0, snaps);
          pass.end();
          // Only completed passes initialize their attachments. A failed
          // MRT or depth setup must not turn the next clear into a load.
          if (dt) touched.set(dt.view, ds);
          for (const [slot, att] of colors.entries()) {
            if (att) touched.set(att.view, slots[slot]);
          }
          // Report pass participation, not rasterized fragments. A successful
          // draw may still be clipped, masked out, or completely black.
          for (const [entry, serial] of seenTex) {
            if (entry.storeBlocks && this.draws > before) {
              entry.storeBlocks(enc);
              if (++this.bc4Writes === 1)
                this.push('[bc4] first block write ' + entry.width + 'x' + entry.height);
            }
            this.targetWriters.set(entry.tex, { frame: f, serial, draws: this.draws - before });
          }
          if(!colors.length)this.depthOnlyPasses++;
          if (colors.length && !t0.storeBlocks) frameTarget = t0;
        }
        // Resume with loadOp=load on the same subresources. The worker
        // must neither count nor present this unfinished guest frame.
        if (partial) continue;
        if (frameTarget && !explicitPresent && frameTarget.tex.dimension !== '3d') {
          this.blitToCanvas(device, enc, gpu, frameTarget);
          lastTarget = frameTarget;
        }
        this.frames++;
        // Retain first-use state only when the same frame resumes later.
        if (!deferred.length || (deferred[0].frame !== undefined ? deferred[0].frame : 0) !== f)
          this.frameTouched.delete(f);
      }

      /* Present exactly the window image. Offscreen volume/LUT passes are
         still encoded above, but must never be sent to the 2D canvas blitter.
         The window snapshot also resolves images not previously used as RTs. */
      {
        const mod = this.getModule();
        if (!partial && mod && typeof mod._nx_nvn_present_storage_lo === 'function') {
          const lo = mod._nx_nvn_present_storage_lo() >>> 0;
          const hi = (typeof mod._nx_nvn_present_storage_hi === 'function')
            ? mod._nx_nvn_present_storage_hi() >>> 0 : 0;
          const g = lo + hi * 4294967296;
          if (g) {
            const serial = typeof mod._nx_nvn_present_snapshot === 'function'
              ? mod._nx_nvn_present_snapshot() >>> 0 : 0;
            const desc = serial ? this.textureDesc(0, serial) : null;
            const e = serial
              ? (desc && desc.guest === g ? this.textureFor(device, 0, serial, '2d') : null)
              : this.presentedEntry(g);
            if (e && e.view) {
              // The window crop only affects presentation. Diagnostics
              // and later texture reads still see the full allocation.
              this.blitToCanvas(device, enc, gpu, e, mod._nx_nvn_present_crop?.() ?? 0n);
              lastTarget = e;
              windowStorage = g;
            } else if (this.presMiss !== g) {
              this.presMiss = g;
              this.push('[pres] no replayed texture for presented storage ' + g.toString(16));
            }
          }
        }
      }

      this.prependPending(newest);
      // Canvas textures expire when control returns to the browser. Submit
      // this frame before any asynchronous readback, which must also observe
      // this frame's writes rather than the previous contents.
      device.queue.submit([enc.finish()]);
      for (const t of snapTextures) { try { t.destroy(); } catch (e) {} }
      // A few full scene frames can span an entire diagnostic interval.
      // Also sample by submitted work during late traces, keeping the
      // normal frame cadence and limiting extra window copies.
      const denseSample = this.traceWindow && windowStorage &&
        (this.windowSamples || 0) < 64 && this.draws - (this.lastProbeDraw || 0) >= 32768;
      if (lastTarget && (denseSample || this.frames - (this.lastProbe || 0) >= 120)) {
        this.lastProbeDraw = this.draws;
        this.lastProbe = this.frames;
        // Pair the existing readback with the last pass on this allocation.
        // Only dense sampling is capped. Keep the writer for each regular
        // 120-frame probe so a late black frame cannot lose its identity.
        if (windowStorage) {
          this.windowSamples = (this.windowSamples || 0) + 1;
          const writer = this.targetWriters.get(lastTarget.tex);
          this.push('[window-pass] storage_va=0x' + windowStorage.toString(16) +
                    ' replay_frame_u32=' + this.frames + ' guest_frame_u32=' +
                    (writer?.frame ?? 'unknown') + ' serial_u32=' + (writer?.serial || 0) +
                    ' draws_u32=' + (writer?.draws || 0));
        }
        await this.probeTarget(device, lastTarget);
      }
      if (this.frames === 1)
        this.push('nvn-replay: first frame ' + todo.length + ' draws, ' +
                  this.pipeCache.size + ' layouts, clear ' +
                  clear.map((v) => v.toFixed(2)).join(','));
    } catch (e) {
      this.skip('frameError');
      if (this.reasons.frameError === 1)
        this.push('nvn-replay: frame error: ' + String((e && e.message) || e).slice(0, 300));
    } finally {
      this.prependPending(deferred);
      this.busy = false;
    }
  }

  /* Apply nvnTextureWriteTexels records to WebGPU textures. The source rows
     are linear, exactly what writeTexture wants, so no swizzle is needed. */
  /* One draw inside an already-open pass. */
  drawPacket(pass, { p, pipe }, device, cache, gpu, target, snaps) {
    /* One-shot: dump the per-frame UI/loading quad's guest buffers to see
       whether its geometry and uniforms are degenerate. */
    if (!this.drawDumped && (p.prog >>> 0) === 0x9892a128) {
      this.drawDumped = 1;
      const heap = this.getModule().HEAPU8;
      const hex = (host, len) => {
        if (host < 0) return '-';
        let s = '';
        for (let i = 0; i < len && host + i < heap.length; i++)
          s += (heap[host + i] < 16 ? '0' : '') + heap[host + i].toString(16);
        return s;
      };
      const vb0 = p.vb[0] ? this.hostOffset(p.vb[0].addr) : -1;
      const idx = this.hostOffset(p.indexAddr);
      const ub0 = p.ub[0] ? this.hostOffset(p.ub[0].addr) : -1;
      const tdesc = p.tex && p.tex[0] ? this.textureDesc(p.tex[0].handle, p.tex[0].serial) : null;
      const rts = (p.rtsnap || []).filter((x) => x).slice(0, 4).map((s) => {
        const d = this.textureDesc(0, s);
        return d ? { s, g: d.guest.toString(16), w: d.width, h: d.height, f: d.format } : { s, miss: 1 };
      });
      const ub = (p.ub || []).slice(0, 8).map((u) => {
        const h = this.hostOffset(u.addr);
        let nz = 0, words = [];
        if (h >= 0) {
          const n = Math.min(u.size >>> 0, 65536);
          for (let i = 0; i < n; i += 64) if (heap[h + i]) nz++;
          for (let i = 0; i < Math.min(64, n >>> 2); i++)
            words.push(new DataView(heap.buffer).getUint32(h + i * 4, true).toString(16));
        }
        return { s: u.stage, i: u.idx, a: (u.addr >>> 0).toString(16), n: u.size,
                 nz64: nz, words, b: hex(h, 32) };
      });
      this.push('[drawd] prog=0x9892a128 count=' + p.count + ' indexed=' + !!p.indexed +
                ' vbN=' + p.vb.length + ' ubN=' + p.ub.length + ' tex=' +
                JSON.stringify(p.tex) + ' rt=' + JSON.stringify(p.rtsnap) +
                ' depth=' + p.depthsnap + ' blend=' + (p.blendState || 0).toString(16) +
                ' shaders=' + pipe.vs + '/' + pipe.ps +
                ' texd=' + JSON.stringify(tdesc && { g: tdesc.guest.toString(16), w: tdesc.width,
                                                     h: tdesc.height, f: tdesc.format, host: tdesc.host }) +
                ' rtd=' + JSON.stringify(rts) +
                ' vb0=' + hex(vb0, 32) + ' idx=' + hex(idx, 16) +
                ' ub=' + JSON.stringify(ub) + ' vp=' + JSON.stringify(p.vp) +
                ' sc=' + JSON.stringify(p.sc));
    }
    const bg = this.bindGroup(device, pipe, p, cache, snaps);
    if (!bg) return;
    const heap = this.getModule().HEAPU8;
    const bufs = [];
    let ok = true;
    for (const [gpuSlot,vb] of pipe.buffers.entries()) {
      if (vb.merge) {
        /* Interleave two instance streams that were merged to stay within the
           eight-buffer WebGPU layout limit.  Each instance record of `stride`
           bytes lands at 2*stride*i (+stride for the second stream). */
        const [sa, sb] = vb.merge;
        const ba = p.vb[sa.slot], bb = p.vb[sb.slot];
        if (!ba || !ba.addr || !bb || !bb.addr) { ok = false; break; }
        const ha = this.hostOffset(ba.addr), hb = this.hostOffset(bb.addr);
        if (ha < 0 || hb < 0) { ok = false; break; }
        const stride = sa.arrayStride;
        const availA = Math.min(ba.size >>> 0, heap.length - ha);
        const availB = Math.min(bb.size >>> 0, heap.length - hb);
        const n = Math.max(1, p.instances >>> 0);
        if (!stride || !heap.length) { ok = false; break; }
        const gb = device.createBuffer({ size: Math.max(4, align4(n * stride * 2)),
                                         usage: GPUBufferUsage.VERTEX,
                                         mappedAtCreation: true });
        const dst = new Uint8Array(gb.getMappedRange());
        const copy = Math.min(n, Math.floor(availA / stride), Math.floor(availB / stride));
        for (let i = 0; i < copy; i++) {
          dst.set(heap.subarray(ha + i * stride, ha + (i + 1) * stride), i * stride * 2);
          dst.set(heap.subarray(hb + i * stride, hb + (i + 1) * stride), i * stride * 2 + stride);
        }
        gb.unmap();
        bufs.push({ slot: gpuSlot, buf: gb });
        continue;
      }
      const bound = p.vb[vb.slot];
      if (!bound || !bound.addr) { ok = false; break; }
      const host = this.hostOffset(bound.addr);
      if (host < 0) { ok = false; break; }
      const size = vb.conversions?bound.size>>>0:Math.max(bound.size >>> 0, vb.arrayStride * Math.max(1, p.count));
      const len = Math.min(size, heap.length - host);
      if (!len) { ok = false; break; }
      let bytes=heap.subarray(host,host+len);
      if(vb.conversions) {
        try {
          let indices=null;
          if(p.indexed&&vb.stepMode!=='instance') {
            const indexHost=this.hostOffset(p.indexAddr);
            if(indexHost<0)throw new Error('unmapped packed vertex indices');
            indices=heap.subarray(indexHost,indexHost+(INDEX_BYTES[p.itype]||0)*p.count);
          }
          const required=vertexRequiredBytes(p,vb,indices);
          if(required>len)throw new Error('packed vertex source exceeds bound buffer');
          bytes=repackVertexStream(bytes.subarray(0,required),vb,device.limits.maxBufferSize);
          this.convertedVertexStreams++;this.convertedVertices+=bytes.length/vb.arrayStride;
        }catch(e){
          this.skip('vertexConversion');
          let idgest=null;
          try{if(p.indexed){const ih=this.hostOffset(p.indexAddr),esz=INDEX_BYTES[p.itype]||2;if(ih>=0){const h2=this.getModule().HEAPU8;let mx=0,mn=65535;const dv2=new DataView(h2.buffer,ih,p.count*esz);for(let k=0;k<p.count;k++){const v=esz===1?dv2.getUint8(k):esz===2?dv2.getUint16(k*2,true):dv2.getUint32(k*4,true);if(v>mx)mx=v;if(v<mn)mn=v;}idgest={maxIndex:mx,minIndex:mn,reqBytes:(mx)*vb.sourceStride+vb.sourceNeed};}}}catch(e2){idgest={err:String(e2)};}
          if(this.reasons.vertexConversion<=8)this.push('[vertex-conversion] '+JSON.stringify({error:String(e.message),source:bound.addr,size:bound.size,prog:p.prog,seq:p.seq,indexed:!!p.indexed,count:p.count,first:p.first,instances:p.instances,itype:p.itype,indexAddr:p.indexAddr,va:p.va,vs:p.vs,vb:p.vb,idgest,plan:vb}));
          ok=false;break;
        }
      }
      const gb = device.createBuffer({ size: Math.max(4, align4(bytes.length)),
                                       usage: GPUBufferUsage.VERTEX,
                                       mappedAtCreation: true });
      new Uint8Array(gb.getMappedRange()).set(bytes);
      gb.unmap();
      bufs.push({ slot: gpuSlot, buf: gb });
    }
    let ib = null, ifmt = null;
    if (p.indexed) {
      const esz = INDEX_BYTES[p.itype] || 2;
      const bytes = esz * p.count;
      if (esz === 1) {
        /* WebGPU has no uint8 index format: widen to uint16. */
        const host = this.hostOffset(p.indexAddr);
        if (host >= 0 && host + bytes <= heap.length) {
          const out = new Uint16Array(p.count);
          for (let i = 0; i < p.count; i++) out[i] = heap[host + i];
          ib = device.createBuffer({ size: align4(p.count * 2),
                                     usage: GPUBufferUsage.INDEX,
                                     mappedAtCreation: true });
          new Uint8Array(ib.getMappedRange()).set(new Uint8Array(out.buffer));
          ib.unmap();
          ifmt = 'uint16';
        }
      } else {
        ib = this.guestBuffer(device, p.indexAddr, bytes, GPUBufferUsage.INDEX);
        ifmt = esz === 2 ? 'uint16' : 'uint32';
      }
      if (!ib) ok = false;
    }
    if (!ok) { for(const item of bufs)item.buf.destroy();if(ib)ib.destroy();this.skip('buffers');return; }

    const W = target ? target.width : gpu.canvasW;
    const H = target ? target.height : gpu.canvasH;
    pass.setPipeline(pipe.pipeline);
    pass.setBindGroup(0, bg);
    for (const { slot, buf } of bufs) pass.setVertexBuffer(slot, buf);
    if (p.indexed) pass.setIndexBuffer(ib, ifmt);
    if (p.vp.length === 4 && p.vp[2] > 0 && p.vp[3] > 0)
      pass.setViewport(p.vp[0], p.vp[1], p.vp[2], p.vp[3], 0, 1);
    if (p.sc.length === 4 && p.sc[2] > 0 && p.sc[3] > 0) {
      const x = Math.max(0, Math.min(p.sc[0], W));
      const y = Math.max(0, Math.min(p.sc[1], H));
      const w = Math.max(0, Math.min(p.sc[2], W - x));
      const h = Math.max(0, Math.min(p.sc[3], H - y));
      if (w && h) pass.setScissorRect(x, y, w, h);
    }
    const instances = Math.max(1, p.instances >>> 0);
    if (p.indexed) pass.drawIndexed(p.count, instances, 0, p.first >>> 0, 0);
    else pass.draw(p.count, instances, p.first >>> 0, 0);
    // Count only draws that reached the GPU with a real depth attachment.
    // Log once per descriptor, bounded by the six-bit state space.
    if (p.depthsnap && p.depthState !== undefined) {
      const bits = p.depthState;
      if (!this.depthModes[bits]) this.push('[depth-state] bits_u32=' + bits + ' serial_u32=' + p.depthsnap);
      this.depthModes[bits] = (this.depthModes[bits] || 0) + 1;
    }
    if ((p.prog >>> 0) === 0xa538cc08) this.compositor.drawn++;
    this.draws++;
    this.stats.last = { prog: p.prog, count: p.count, indexed: !!p.indexed,
                        buffers: bufs.length, ub: p.ub.length };
  }

  /* Read back the final target now and then: evidence of whether the draws
     put any colour on screen independent of when a screenshot is taken. */
  async probeTarget(device, src) {
    if (!src || src.format !== 'rgba8unorm') return;
    const bpr = Math.ceil(src.width * 4 / 256) * 256;
    let buf;
    try {
      buf = device.createBuffer({ size: bpr * src.height,
                                  usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
      const enc = device.createCommandEncoder();
      enc.copyTextureToBuffer({ texture: src.tex, mipLevel: 0, origin: [0, 0, 0] },
                              { buffer: buf, bytesPerRow: bpr, rowsPerImage: src.height },
                              [src.width, src.height, 1]);
      device.queue.submit([enc.finish()]);
      await buf.mapAsync(GPUMapMode.READ);
      const a = new Uint8Array(buf.getMappedRange());
      let nz = 0, maxv = 0;
      for (let i = 0; i < a.length; i += 4) {
        const v = a[i] + a[i + 1] + a[i + 2];
        if (v) nz++;
        if (v > maxv) maxv = v;
      }
      const total = (a.length / 4) || 1;
      buf.unmap();
      buf.destroy();
      this.push('nvn-replay: target ' + src.width + 'x' + src.height + ' non-black ' +
                (100 * nz / total).toFixed(1) + '% max ' + maxv + ' @frame ' + this.frames);
    } catch (e) {
      try { if (buf) { buf.destroy(); } } catch (e2) {}
      if (this.probeErr !== 1) { this.probeErr = 1;
        this.push('nvn-replay: target probe failed: ' + String((e && e.message) || e).slice(0, 160)); }
    }
  }

  /* Copy the final target onto the swapchain with a fullscreen triangle. */
  blitToCanvas(device, enc, gpu, src, crop = 0n) {
    if (!this._blit) {
      const code = '@group(0) @binding(0) var samp: sampler;\n' +
        '@group(0) @binding(1) var img: texture_2d<f32>;\n' +
        '@group(0) @binding(2) var<uniform> rect: vec4<f32>;\n' +
        'struct V { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32> };\n' +
        '@vertex fn vs(@builtin(vertex_index) i: u32) -> V {\n' +
        '  var p = array<vec2<f32>,3>(vec2(-1.0,-1.0), vec2(-1.0,3.0), vec2(3.0,-1.0));\n' +
        '  var t = array<vec2<f32>,3>(vec2(0.0,1.0), vec2(0.0,-1.0), vec2(2.0,1.0));\n' +
        '  return V(vec4<f32>(p[i], 0.0, 1.0), t[i]);\n' +
        '}\n' +
        // Clamp to texel centers so linear filtering cannot bleed the
        // surrounding padding into an upscaled window.
        '@fragment fn fs(v: V) -> @location(0) vec4<f32> {\n' +
        '  let size = vec2<f32>(textureDimensions(img));\n' +
        '  let extent = select(size, rect.zw, rect.z > 0.0);\n' +
        '  let uv = rect.xy + clamp(v.uv * extent, vec2(0.5), extent - vec2(0.5));\n' +
        '  return textureSample(img, samp, uv / size);\n' +
        '}\n';
      const mod = device.createShaderModule({ code });
      this._blit = device.createRenderPipeline({
        layout: 'auto',
        vertex: { module: mod, entryPoint: 'vs' },
        fragment: { module: mod, entryPoint: 'fs', targets: [{ format: gpu.format }] },
        primitive: { topology: 'triangle-list' },
      });
      this._blitRect = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
      this._blitSampler = device.createSampler({ magFilter: 'linear', minFilter: 'linear' });
    }
    // One explicit window per submission. Update only when the packed
    // Wasm rectangle changes. Zero also resets the fallback present path.
    if (this._blitCrop !== crop) {
      const rect = new Float32Array([0n, 16n, 32n, 48n].map(shift => Number((crop >> shift) & 0xffffn)));
      device.queue.writeBuffer(this._blitRect, 0, rect);
      this._blitCrop = crop;
      if (crop && !this._loggedCrop) {
        this._loggedCrop = true;
        this.push('[window-blit] crop=' + rect.join(',') + ' source=' + src.width + 'x' + src.height);
      }
    }
    const bg = device.createBindGroup({
      layout: this._blit.getBindGroupLayout(0),
      entries: [{ binding: 0, resource: this._blitSampler },
                { binding: 1, resource: src.view },
                { binding: 2, resource: { buffer: this._blitRect } }],
    });
    const pass = enc.beginRenderPass({ colorAttachments: [{
      view: gpu.ctx.getCurrentTexture().createView(),
      clearValue: { r: 0, g: 0, b: 0, a: 1 }, loadOp: 'clear', storeOp: 'store' }] });
    pass.setPipeline(this._blit);
    pass.setBindGroup(0, bg);
    pass.draw(3);
    pass.end();
    this.blits = (this.blits || 0) + 1;
    if (this.blits === 1) this.push('nvn-replay: first blit ' + src.width + 'x' + src.height + ' ' + src.format);
  }
}
