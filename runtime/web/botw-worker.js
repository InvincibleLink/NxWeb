// Runs the wasm game in a Web Worker so synchronous Range reads (XHR) and
// Atomics.wait are legal, and the page stays responsive. The guest boots on its
// own thread so this worker can report progress while it runs.
import { NVN_DRAW_SIZE, NVN_SNAPSHOT_END, readDrawCompute, readDrawDepth, readDrawTextures, readDrawUniforms } from './nvn-draw.js';
import { NvnReplayer } from './nvn-replay.js';
import { requestGameDevice } from './gpu-device.js';
import { threadSnapshots, guestMemorySnapshot } from './guest-diagnostics.js';
/* How long the guest may run before the worker reports `done`. The page
   forwards its query string to this worker, so `botw.html?limit=600000` turns
   a soak run into a ten-minute one; the default suits the short bring-up
   specs. */
const RUN_LIMIT_MS = (() => {
  try {
    const v = Number(new URL(self.location.href).searchParams.get('limit'));
    return Number.isFinite(v) && v > 0 ? v : 150000;
  } catch { return 150000; }
})();
// Optional read-only late-wait evidence; bounded independently of guest progress.
const TRACE_LATE_STACKS = new URLSearchParams(location.search).get('traceStacks') === '1';
let logs = [];
function post(type, extra) { postMessage({ type, ...extra }); }
function push(s) { const t = String(s); logs.push(t); if (logs.length > 400000) logs.shift(); post('log', { s: t }); }

/* ---------- C1: WebGPU swapchain in the worker ----------
   The page transfers an OffscreenCanvas here. The first MVP is a clear+present
   loop whose animation phase is driven by the guest's audio-frame counter, so a
   visible canvas proves the present path end to end. NVN draw translation
   (Phase C2) will replace the test shader. */
let screenCanvas = null;
let nxModule = null;
let gpu = null;               /* { device, ctx, pipeline, ubo, format } */
const _paceParam = new URLSearchParams(location.search).get('pace');
const PACE = _paceParam === '1' || _paceParam === '2';
/* pace=1 also pauses at stage 11 until the load reports finished; pace=2 keeps
   replaying at stage 11 (diagnostic: does the load need frame progress?). */
const PACE_LOADAWARE = _paceParam === '1';
let gpuFailed = false;
let nvnReplay = null;         /* NvnReplayer: captured NVN draws -> WebGPU */
const gpuErrors = { count: 0, messages: [], causes: [] };

let gpuStarting = false;
async function setupGpu() {
  /* The canvas handoff and module init can both call this; the async adapter
     request must not run twice or two devices (and two replays) would race for
     the canvas. */
  if (gpu || gpuFailed || gpuStarting || !screenCanvas) return;
  gpuStarting = true;
  try {
    if (!navigator.gpu) { throw new Error('navigator.gpu unavailable'); }
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) throw new Error('no WebGPU adapter');
    const device = await requestGameDevice(adapter);
    device.addEventListener('uncapturederror', (event) => {
      gpuErrors.count++;
      const message = String(event.error?.message || event.error);
      if (!message.startsWith('[Invalid ') && gpuErrors.causes.length < 8 &&
          !gpuErrors.causes.includes(message)) gpuErrors.causes.push(message);
      if (gpuErrors.messages.length < 8 && !gpuErrors.messages.includes(message)) {
        gpuErrors.messages.push(message);
        push('webgpu: uncaptured error: ' + message);
      }
    });
    device.lost.then((info) => push('webgpu device lost: ' + info.message));
    const ctx = screenCanvas.getContext('webgpu');
    const format = navigator.gpu.getPreferredCanvasFormat();
    ctx.configure({ device, format, alphaMode: 'opaque' });
    const module = device.createShaderModule({
      code: `
        struct U { phase: f32, frames: f32, waits: f32, pad: f32 };
        @group(0) @binding(0) var<uniform> u: U;
        @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
          var p = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));
          return vec4f(p[i], 0.0, 1.0);
        }
        @fragment fn fs(@builtin(position) pos: vec4f) -> @location(0) vec4f {
          let uv = pos.xy / vec2f(1280.0, 720.0);
          let sweep = smoothstep(0.08, 0.0, abs(uv.x - fract(u.phase * 0.25)));
          let grid = step(0.982, fract(uv.x * 32.0)) + step(0.984, fract(uv.y * 18.0));
          let a = 0.12 * sweep + 0.06 * min(grid, 1.0);
          return vec4f(1.0, 1.0, 1.0, a);
        }` });
    const pipeline = device.createRenderPipeline({
      layout: 'auto',
      vertex: { module, entryPoint: 'vs' },
      fragment: {
        module, entryPoint: 'fs',
        targets: [{
          format,
          blend: {
            color: { srcFactor: 'src-alpha', dstFactor: 'one-minus-src-alpha', operation: 'add' },
            alpha: { srcFactor: 'one', dstFactor: 'one-minus-src-alpha', operation: 'add' },
          },
        }],
      },
      primitive: { topology: 'triangle-list' },
    });
    const ubo = device.createBuffer({ size: 16, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const bind = device.createBindGroup({
      layout: pipeline.getBindGroupLayout(0),
      entries: [{ binding: 0, resource: { buffer: ubo } }],
    });
    gpu = { device, ctx, pipeline, ubo, bind, format,
            canvasW: screenCanvas.width, canvasH: screenCanvas.height };
    push('webgpu: adapter ready (' + format + ')');
    /* ?replay=off: diagnostic runs keep the guest and the C-side probes but
       skip draw replay, which otherwise dominates wall-clock time. */
    const replayOff = new URLSearchParams(location.search).get('replay') === 'off';
    if (replayOff) { push('replay: disabled for diagnostics'); return; }
    nvnReplay = new NvnReplayer({
      traceWindow: TRACE_LATE_STACKS,
      getModule: () => nxModule,
      getGpu: () => gpu,
      getManifest: () => shaderManifest,
      programs: shaderPrograms,
      pipelines: programPipelines,
      compiled: shaderCompiled,
      // Resolve guest registrations before deciding to skip an early draw.
      refreshPrograms: () => { scanShaderRing(); pumpShaderQueue(); },
      programPending,
      push,
    });
    setInterval(renderFrame, 16);
  } catch (e) {
    gpuFailed = true;
    push('webgpu setup failed: ' + (e && e.message || e));
  } finally {
    gpuStarting = false;
  }
}

function lastClear() {
  if (!nxModule || typeof nxModule._nx_nvn_last_clear_rgba !== 'function') return null;
  const clears = (typeof nxModule._nx_nvn_clears === 'function') ? Number(nxModule._nx_nvn_clears()) : 1;
  if (!clears) return null;
  const v = nxModule._nx_nvn_last_clear_rgba() >>> 0;
  return [ (v & 0xff) / 255, ((v >>> 8) & 0xff) / 255,
           ((v >>> 16) & 0xff) / 255, ((v >>> 24) & 0xff) / 255 ];
}

function stageState() {
  if (!nxModule || typeof nxModule._nx_nvn_stage_state !== 'function') return -1;
  return Number(nxModule._nx_nvn_stage_state());
}

function loadState() {
  if (!nxModule || typeof nxModule._nx_nvn_load_state !== 'function') return -1;
  return Number(nxModule._nx_nvn_load_state());
}

function renderFrame() {
  /* ?pace=1: while the guest's stage loader is still below the title scene,
     keep the CPU for its loader threads instead of replaying every draw. */
  if (PACE) {
    const st = stageState();
    /* Pause while the stage loader is below the title scene, and also while
       its current load (including the title scene at state 11) is unfinished;
       replaying during either phase starves the guest loader threads. */
    if (st >= 0 && (st < 11 || (PACE_LOADAWARE && st === 11 && loadState() !== 6))) return;
  }
  if (!gpu) return;
  const clear = lastClear() || [0.01, 0.02, 0.04, 1];
  /* Once the guest submits real draws, the placeholder sweep steps aside: each
     tick replays the packets captured since the last one. */
  if (nvnReplay) {
    try { scanDraws(); } catch (e) { /* keep the loop alive */ }
    if (!nvnReplay.busy && nvnReplay.pending.length) {
      // The replay queue needs lookahead to distinguish a large closed
      // frame from the newest frame still being recorded.
      nvnReplay.renderPending(clear).catch(() => {});
      return;
    }
    if (nvnReplay.frames > 0) return;   /* keep the last replayed frame */
  }
  try {
    const frames = nxModule ? Number(nxModule._nx_frames()) : 0;
    const waits = nxModule ? Number(nxModule._nx_frame_waits()) : 0;
    const presents = (nxModule && typeof nxModule._nx_nvn_presents === 'function')
      ? Number(nxModule._nx_nvn_presents()) : 0;
    /* Drift the sweep with real presents once the NVN HLE reports them. */
    const phase = ((presents ? presents : frames) % 600) / 100.0;
    gpu.device.queue.writeBuffer(gpu.ubo, 0,
      new Float32Array([phase, frames, waits, presents]));
    const clearValue = { r: clear[0], g: clear[1], b: clear[2], a: 1 };
    const enc = gpu.device.createCommandEncoder();
    const pass = enc.beginRenderPass({
      colorAttachments: [{
        view: gpu.ctx.getCurrentTexture().createView(),
        clearValue,
        loadOp: 'clear', storeOp: 'store',
      }],
    });
    pass.setPipeline(gpu.pipeline);
    pass.setBindGroup(0, gpu.bind);
    pass.draw(3);
    pass.end();
    gpu.device.queue.submit([enc.finish()]);
  } catch (e) {
    gpu = null; gpuFailed = true;
    push('webgpu render failed: ' + (e && e.message || e));
  }
}

/* ---------- C2: resolve captured shader keys against the offline cache ----------
   nvnProgramSetShaders hashes (control[:key_len] || code[:code_len]) into
   NvnShaderKey records (48 B: prog u64, stage u32, seq u32, key[32]) and
   publishes them with a release store. The worker scans the ring, names each
   key with the prebuilt WGSL manifest, and creates the shader module. A key
   absent from the manifest is reported and its draw will be skipped. */
const STAGE_NAMES = ['vs', 'ps', 'gs', 'tesc', 'tese', 'cs'];
let shaderManifest = null;
let shaderManifestError = null;
let shaderSeqHigh = 0;
const shaderSeen = new Map();       /* key hex -> record (first sighting) */
const shaderPrograms = new Map();   /* prog handle -> {vs, ps, ...} keys */
const keyPrograms = new Map();      /* shader key -> Set(prog) that use it */
const shaderCompiled = new Map();   /* key hex -> { module, code, stage } */
const programPipelines = new Map(); /* prog -> { vs, ps }; draw state builds actual pipelines */
const shaderQueue = [];
const shaderStats = { keys: 0, hits: 0, misses: 0, compiled: 0,
                      compileFailed: 0, queued: 0, pipelines: 0,
                      pipelineFailed: 0, errors: [], pipelineErrors: [] };

async function loadShaderManifest() {
  try {
    const r = await fetch('/build/shader-cache/manifest.json');
    if (!r.ok) throw new Error('HTTP ' + r.status);
    shaderManifest = await r.json();
    const n = shaderManifest && shaderManifest.shaders
      ? Object.keys(shaderManifest.shaders).length : 0;
    push('shader-cache: manifest ' + n + ' shaders');
  } catch (e) {
    shaderManifestError = String((e && e.message) || e);
    push('shader-cache: manifest unavailable: ' + shaderManifestError);
  }
}

function readKeyHex(heap, off) {
  let s = '';
  for (let i = 0; i < 32; i++) s += (heap[off + i] < 16 ? '0' : '') + heap[off + i].toString(16);
  return s;
}

/* C2 gap capture: a shader key absent from the manifest has no WGSL variant.
   The shader ring still carries the guest control/code addresses, so copy the
   bytes out (to the page, then /tmp) for the offline translator. */
function guestHostOffset(va) {
  if (!nxModule || typeof nxModule._nx_nvn_g2p !== 'function') return -1;
  const lo = va >>> 0, hi = Math.floor(va / 4294967296);
  const off = Number(nxModule._nx_nvn_g2p(lo, hi)) >>> 0;
  if (off === 0xffffffff) return -1;
  return (Number(nxModule._nx_nvn_mem_addr()) + off) >>> 0;
}

function bytesB64(heap, off, len) {
  let s = '';
  const CH = 0x8000;
  for (let i = 0; i < len; i += CH) {
    const sub = heap.subarray(off + i, off + Math.min(len, i + CH));
    s += String.fromCharCode.apply(null, sub);
  }
  return btoa(s);
}

function dumpMissedShader(key, stage, control, code) {
  if (!nxModule || !nxModule.HEAPU8) return;
  const heap = nxModule.HEAPU8;
  const ch = guestHostOffset(control), dh = guestHostOffset(code);
  if (ch < 0 || ch + 0x720 > heap.length || dh < 0) return;
  const rd = (o) => (heap[o] | (heap[o + 1] << 8) | (heap[o + 2] << 16) | (heap[o + 3] << 24)) >>> 0;
  const size = rd(ch + 0x20);
  const keyLen = (size >= 0x7cc && size < 0x880) ? size : 0x880;
  const len = rd(ch + 0x704);
  if (!len || len > (16 << 20) || ch + keyLen > heap.length || dh + len > heap.length) return;
  /* The guest's declared variant can be a prefix of a larger SBF entry
     (Ryujinx's parser needs the whole entry), so capture a bounded window past
     the declared length; the key still hashes only control[:key_len]+code[:len]. */
  const take = Math.min(len + 0x8000, heap.length - dh);
  post('shader_dump', { key, stage, declared: len, control: bytesB64(heap, ch, keyLen),
                        code: bytesB64(heap, dh, take) });
}

function noteShaderKey(key, stage, prog, control, code) {
  const stageName = STAGE_NAMES[stage] || ('stage' + stage);
  /* The same shader key is shared by many programs, so the program's stage
     map must be updated for every record, not only the first time the key is
     seen; otherwise most programs never get both stages and their draws are
     skipped as noProgram. */
  if (prog) {
    let p = shaderPrograms.get(prog);
    if (!p) { p = { prog, stages: {} }; shaderPrograms.set(prog, p); }
    if (p.stages[stageName] !== key) {
      p.stages[stageName] = key;
      let list = keyPrograms.get(key);
      if (!list) keyPrograms.set(key, list = new Set());
      list.add(prog);
      maybeBuildPipeline(prog);
    }
  }
  const prev = shaderSeen.get(key);
  if (prev) { prev.sets++; return; }
  const rec = { key, stage, stageName, prog, control, code,
                sets: 1, entry: null, module: null };
  shaderSeen.set(key, rec);
  shaderStats.keys++;
  const entry = shaderManifest && shaderManifest.shaders
    ? shaderManifest.shaders[key] : undefined;
  if (!entry) {
    shaderStats.misses++;
    if (shaderStats.misses <= 8)
      push('shader-cache: miss ' + rec.stageName + ' ' + key.slice(0, 16));
    dumpMissedShader(key, rec.stageName, control, code);
    return;
  }
  shaderStats.hits++;
  rec.entry = entry;
  if (entry.stage !== rec.stageName)
    push('shader-cache: stage mismatch ' + key.slice(0, 16) +
         ' record=' + rec.stageName + ' manifest=' + entry.stage);
  shaderQueue.push(rec);
  shaderStats.queued = shaderQueue.length;
  maybeBuildPipeline(prog);
}

function scanShaderRing() {
  if (!nxModule || !shaderManifest) return;
  const heap = nxModule.HEAPU8;
  if (!heap) return;                       /* needs -sEXPORTED_RUNTIME_METHODS=HEAPU8 */
  const addr = Number(nxModule._nx_nvn_shader_set_addr());
  const cap = Number(nxModule._nx_nvn_shader_set_cap());
  if (!addr || !cap) return;
  /* Ring slots are indexed by seq % cap, so slot order is not publish order.
     Collect every entry newer than the previous scan's high-water mark first
     and process them in seq order; advancing shaderSeqHigh inside the slot
     loop would skip a lower-seq slot that comes after a higher-seq one. */
  const fresh = [];
  let seenHigh = shaderSeqHigh;
  for (let i = 0; i < cap; i++) {
    const off = addr + i * 64;
    const seq = (heap[off + 12] | (heap[off + 13] << 8) |
                 (heap[off + 14] << 16) | (heap[off + 15] << 24)) >>> 0;
    if (!seq || seq <= shaderSeqHigh) continue;
    const stage = (heap[off + 8] | (heap[off + 9] << 8) |
                   (heap[off + 10] << 16) | (heap[off + 11] << 24)) >>> 0;
    const prog = (heap[off] | (heap[off + 1] << 8) | (heap[off + 2] << 16) |
                  (heap[off + 3] << 24)) >>> 0 +
                 (heap[off + 4] | (heap[off + 5] << 8) | (heap[off + 6] << 16) |
                  (heap[off + 7] << 24)) * 4294967296;
    const key = readKeyHex(heap, off + 16);
    /* The publish protocol is a release store on seq; re-reading it detects a
       slot overwritten while the key was being copied (only possible after a
       full ring wrap between polls). */
    const again = (heap[off + 12] | (heap[off + 13] << 8) |
                   (heap[off + 14] << 16) | (heap[off + 15] << 24)) >>> 0;
    if (again !== seq) continue;
    if (seq > seenHigh) seenHigh = seq;
    const control = (heap[off + 48] | (heap[off + 49] << 8) | (heap[off + 50] << 16) |
                     (heap[off + 51] << 24)) >>> 0 +
                    (heap[off + 52] | (heap[off + 53] << 8) | (heap[off + 54] << 16) |
                     (heap[off + 55] << 24)) * 4294967296;
    const code = (heap[off + 56] | (heap[off + 57] << 8) | (heap[off + 58] << 16) |
                  (heap[off + 59] << 24)) >>> 0 +
                 (heap[off + 60] | (heap[off + 61] << 8) | (heap[off + 62] << 16) |
                  (heap[off + 63] << 24)) * 4294967296;
    fresh.push({ seq, key, stage, prog, control, code });
  }
  fresh.sort((a, b) => a.seq - b.seq);
  for (const e of fresh) noteShaderKey(e.key, e.stage, e.prog, e.control, e.code);
  shaderSeqHigh = seenHigh;
}

/* Register compiled stage pairs. Vertex layout, attachments, samples and
   blending only become known in a draw packet; NvnReplayer validates the real
   pipeline there. A speculative default-layout pipeline is not a readiness
   test and must never gate drawing. */
function maybeBuildPipeline(prog) {
  if (!gpu || programPipelines.has(prog)) return;
  const p = shaderPrograms.get(prog);
  if (!p) return;
  const vk = p.stages.vs, pk = p.stages.ps;
  if (!vk || !pk) return;
  const vs = shaderCompiled.get(vk), ps = shaderCompiled.get(pk);
  if (!vs || !ps) return;
  programPipelines.set(prog, { vs: vk, ps: pk });
  shaderStats.pipelines++; // compatibility counter: ready stage pairs, not GPU validation
}

/* Safety net: if a compile callback missed its program (e.g. the stage-key
   association arrived after the compile), the program would never get a
   pipeline and every draw would skip as noProgram.  Sweep periodically. */
function sweepPipelines() {
  if (!gpu) return;
  for (const [prog, p] of shaderPrograms) {
    if (programPipelines.has(prog)) continue;
    const vk = p.stages.vs, pk = p.stages.ps;
    if (vk && pk && shaderCompiled.has(vk) && shaderCompiled.has(pk))
      maybeBuildPipeline(prog);
  }
}

// Wait only for reachable stage pairs with outstanding compilation.
// Missing manifest entries and failed requests cannot complete on retry.
function programPending(prog) {
  const stages = shaderPrograms.get(prog)?.stages;
  if (!stages || programPipelines.has(prog)) return false;
  const vs = shaderSeen.get(stages.vs), ps = shaderSeen.get(stages.ps);
  return !!(vs?.entry && ps?.entry && !vs.failed && !ps.failed && (!vs.module || !ps.module));
}

let compileInFlight = 0;
let npDiagDone = false;   /* one-shot: why is a program missing its pipeline? */
function pumpShaderQueue() {
  if (!gpu) return;
  while (compileInFlight < 16 && shaderQueue.length) {
    const rec = shaderQueue.shift();
    shaderStats.queued = shaderQueue.length;
    if (shaderCompiled.has(rec.key)) { maybeBuildPipeline(rec.prog); continue; }
    compileInFlight++;
    const url = '/build/shader-cache/' + rec.entry.wgsl;
    fetch(url)
      .then((r) => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.text(); })
      .then((code) => {
        const mod = gpu.device.createShaderModule({ code, label: rec.key.slice(0, 16) });
        return mod.getCompilationInfo().then((info) => {
          const errs = info.messages.filter((m) => m.type === 'error');
          if (errs.length)
            throw new Error(errs.map((m) => m.lineNum + ':' + m.linePos + ' ' + m.message).join('; '));
          shaderCompiled.set(rec.key, { module: mod, code, stage: rec.stageName });
          rec.module = mod;
          shaderStats.compiled++;
          const users = keyPrograms.get(rec.key);
          if (users) for (const prog of users) maybeBuildPipeline(prog);
          else maybeBuildPipeline(rec.prog);
        });
      })
      .catch((e) => {
        rec.failed = true;
        shaderStats.compileFailed++;
        if (shaderStats.errors.length < 8) {
          const s = 'shader-cache: compile failed ' + rec.stageName + ' ' +
                    rec.key.slice(0, 16) + ': ' + ((e && e.message) || e);
          shaderStats.errors.push(s);
          push(s);
        }
      })
      .finally(() => { compileInFlight--; });
  }
}

/* ---------- C1: draw packet ring ----------
   One packet per NVN draw, published with the command-buffer state that was
   live at submission (program, vertex arrays/streams/buffers, uniforms,
   textures, viewport/scissor, render targets). Layout mirrors NvnDrawPacket in
   runtime/src/nvn_hle.c; the wasm size export guards against drift. */
const NVN_DRAW_SAMPLE_MAX = 32;
let drawSeen = 0;
let drawLayout = null;
let nvnColorOff = 0, nvnBlendOff = 0;
let nvnBlendStatesOff = 0;   /* packet offsets of the blend state */
const drawStats = { total: 0, overwritten: 0, depthClears: 0, depthBindings: 0, indexed: 0, arrays: 0, withProg: 0, withVb: 0,
                    withUb: 0, extendedUb: 0, withTex: 0, wideTextures: 0, withColor: 0, withDepth: 0, inlineUniforms: 0, inlineBytes: 0 };
let drawSamples = [];
const drawSampleRoom = { all: 8, prog: 8, vb: 8, va: 8 };

function drawSnapshot() {
  return { seen: drawSeen, samples: drawSamples,
           layout: drawLayout, stats: { ...drawStats } };
}

function scanDraws() {
  if (!nxModule || typeof nxModule._nx_nvn_draw_count !== 'function') return;
  const heap = nxModule.HEAPU8;
  if (!heap) return;
  const total = Number(nxModule._nx_nvn_draw_count()) >>> 0;
  const addr = Number(nxModule._nx_nvn_draw_addr()) >>> 0;
  const size = Number(nxModule._nx_nvn_draw_size()) >>> 0;
  const slots = Number(nxModule._nx_nvn_draw_slots()) >>> 0;
  drawLayout = { size, slots, addr: !!addr };
  if (!total || !addr || !slots || size < NVN_DRAW_SIZE) return;
  if (!nvnColorOff && typeof nxModule._nx_nvn_draw_color_state_off === 'function') {
    nvnColorOff = Number(nxModule._nx_nvn_draw_color_state_off()) >>> 0;
    nvnBlendOff = Number(nxModule._nx_nvn_draw_blend_state_off()) >>> 0;
    if (typeof nxModule._nx_nvn_draw_blend_states_off === 'function')
      nvnBlendStatesOff = Number(nxModule._nx_nvn_draw_blend_states_off()) >>> 0;
  }
  // These packets were overwritten before decoding. Count them separately
  // from evictions of decoded packets while the GPU is compiling pipelines.
  if (total - drawSeen > slots) {
    const lost = total - drawSeen - slots;
    if (!drawStats.overwritten) push('[draw-ring] overwritten_u32=' + lost + ' slots_u32=' + slots);
    drawStats.overwritten += lost;
    drawSeen = total - slots;
  }
  const dv = new DataView(heap.buffer);
  const inlineCopies = new Map();
  const at = addr;                                            /* heap address of slot 0 */
  const u64 = (o) => dv.getUint32(o, true) + dv.getUint32(o + 4, true) * 4294967296;
  for (let i = drawSeen; i < total; i++) {
    const p = at + (i % slots) * size;
    const seq = dv.getUint32(p, true);
    if (seq !== i + 1) break; // reservation is not publication; wait for this slot
    /* Scalar header first, then re-check the sequence after the body: the
       publish is a release store, so a stable seq means the copy is complete. */
    const indexed = dv.getUint32(p + 4, true);
    const prim = dv.getUint32(p + 8, true);
    const itype = dv.getUint32(p + 12, true);
    const count = dv.getUint32(p + 16, true);
    const instances = dv.getUint32(p + 20, true);
    const first = dv.getUint32(p + 24, true);
    /* These are guest virtual addresses, reported raw for now; the replay
       layer maps them through the NVN memory window later. */
    const cb = u64(p + 32), prog = u64(p + 40), indexAddr = u64(p + 48);
    const nva = Math.min(dv.getUint32(p + 56, true), 16);
    const nvs = Math.min(dv.getUint32(p + 60, true), 16);
    const nvb = Math.min(dv.getUint32(p + 64, true), 16);
    const ncolor = Math.min(dv.getUint32(p + 68, true), 8);
    const pkt = { seq, slot: i % slots, indexed, prim, itype, count, instances, first,
                  cb, prog, indexAddr, nva, nvs, nvb, ncolor,
                  va: [], vs: [], vb: [],
                  color: 0, depth: 0, vp: [], dr: [], sc: [] };
    for (let k = 0; k < nva; k++) pkt.va.push(dv.getUint32(p + 72 + k * 4, true));
    for (let k = 0; k < nvs; k++) pkt.vs.push(u64(p + 136 + k * 8));
    for (let k = 0; k < nvb; k++) {
      pkt.vb.push({ addr: u64(p + 264 + k * 8), size: u64(p + 392 + k * 8) });
    }
    // Preserve per-slot snapshot versions for both packet layouts.
    // Keep the same sparse stage/index addressing as the C reader.
    pkt.ub = readDrawUniforms(p, size, u64);
    for (const uniform of pkt.ub) {
      // Cache only after reading the version for this exact sequence.
      // Equal addresses can hold different data in adjacent draw calls.
      const { stage: s, idx: k, addr: a } = uniform;
      if (typeof nxModule._nx_nvn_draw_uniform_read === 'function') {
        const length = nxModule._nx_nvn_draw_uniform_read(seq, s, k) >>> 0;
        if (length) {
          const version = nxModule._nx_nvn_uniform_version() >>> 0;
          // Subranges can share a version but differ in address or length.
          // Include both before reusing an immutable copy across packets.
          const key = version + ':' + a + ':' + length;
          let snapshot = inlineCopies.get(key);
          if (!snapshot) {
            const ptr = nxModule._nx_nvn_uniform_scratch() >>> 0;
            snapshot = {version,bytes:heap.slice(ptr,ptr+length)};inlineCopies.set(key,snapshot);
          }
          uniform.snapshot = snapshot;
        }
      }
    }
    // Keep the entire sampled table separate from the eight color outputs.
    // The target and frame fields follow the original 96 snapshot serials.
    pkt.tex = readDrawTextures(dv, p, size, u64);
    const ntex = pkt.tex.length;
    pkt.rtsnap = [];
    pkt.depthsnap = 0;
    if (size >= NVN_SNAPSHOT_END + 36) {
      for (let k = 0; k < ncolor; k++)
        pkt.rtsnap.push(dv.getUint32(p + NVN_SNAPSHOT_END + k * 4, true));
      pkt.depthsnap = dv.getUint32(p + NVN_SNAPSHOT_END + 32, true);
      // Older packets lack a frame id. Leave it undefined so they use
      // the unframed batch path instead of waiting forever for frame 1.
      if (size >= NVN_SNAPSHOT_END + 40)
        pkt.frame = dv.getUint32(p + NVN_SNAPSHOT_END + 36, true);
    }
    pkt.colorIds = [];
    for (let k = 0; k < ncolor; k++) {
      const c = u64(p + 1672 + k * 8);
      if (c) { pkt.color++; if (pkt.colorIds.length < 8) pkt.colorIds.push(c); }
    }
    pkt.depth = u64(p + 1736);
    for (let k = 0; k < 4; k++) pkt.vp.push(dv.getFloat32(p + 1744 + k * 4, true));
    for (let k = 0; k < 2; k++) pkt.dr.push(dv.getFloat32(p + 1760 + k * 4, true));
    for (let k = 0; k < 4; k++) pkt.sc.push(dv.getInt32(p + 1768 + k * 4, true));
    pkt.colorState = (nvnColorOff && size >= nvnColorOff + 4)
      ? dv.getUint32(p + nvnColorOff, true) : 0;
    pkt.blendState = (nvnBlendOff && size >= nvnBlendOff + 8)
      ? u64(p + nvnBlendOff) : 0;
    if (nvnBlendStatesOff && size >= nvnBlendStatesOff + 64) {
      pkt.blendStates = [];
      for (let k = 0; k < 8; k++) pkt.blendStates.push(u64(p + nvnBlendStatesOff + k * 8));
    }
    readDrawDepth(dv, p, size, pkt);
    if (dv.getUint32(p, true) !== seq) continue;              /* overwritten mid-read */
    drawSeen = i + 1;
    if (pkt.indexed === 2) {
      const c = readDrawCompute(dv, p, size, u64);
      pkt.dispatch = true;
      pkt.groups = [pkt.count, pkt.instances, pkt.first];
      pkt.sbuf = c.buffers;
      pkt.images = c.images;
      drawStats.dispatches = (drawStats.dispatches || 0) + 1;
      if (nvnReplay) nvnReplay.enqueue(pkt);
      continue;
    }
    if (pkt.indexed === 3) {
      pkt.colorClear = { index: pkt.count, mask: pkt.instances,
                         color: pkt.vp.length === 4 ? pkt.vp.slice() : [0, 0, 0, 1] };
      drawStats.colorClears = (drawStats.colorClears || 0) + 1;
      if (nvnReplay) nvnReplay.enqueue(pkt);
      continue;
    }
    // Consume clear records in sequence even without geometry. Keep them
    // out of all draw counters and out of program/vertex sample quotas.
    if (pkt.depthClear !== undefined) {
      drawStats.depthClears++;
      if (nvnReplay) nvnReplay.enqueue(pkt);
      continue;
    }
    if (pkt.depthState !== undefined) drawStats.depthBindings++;
    for (const u of pkt.ub) if (u.snapshot) {
      drawStats.inlineUniforms++;drawStats.inlineBytes += u.snapshot.bytes.length;
    }
    drawStats.total++;
    if (indexed) drawStats.indexed++; else drawStats.arrays++;
    if (prog) drawStats.withProg++;
    if (nvb || pkt.vb.some((v) => v.addr || v.size)) drawStats.withVb++;
    if (pkt.ub.length) drawStats.withUb++;
    // Count stable captures even when compilation later defers the draw.
    // One example is sufficient to confirm the extended ABI is live.
    const extra = pkt.ub.find(u => u.idx >= 4);
    if (extra && ++drawStats.extendedUb === 1)
      push('[draw-uniform] sequence_u32=' + seq + ' stage_u32=' + extra.stage +
           ' slot_u32=' + extra.idx + ' address_va=0x' + extra.addr.toString(16));
    if (ntex) drawStats.withTex++;
    // Count only stable packets. Keep one example of formerly clipped input.
    if (ntex > 8 && ++drawStats.wideTextures === 1)
      push('[draw-textures] sequence_u32=' + seq + ' bindings_u32=' + ntex);
    if (pkt.color) drawStats.withColor++;
    if (pkt.depth) drawStats.withDepth++;
    /* Hand drawable packets to the WebGPU replay path. Packets without a bound
       program are loading-time command buffers; they have no geometry. */
    if (prog && count && nvnReplay) nvnReplay.enqueue(pkt);
    const tag = (prog && drawSampleRoom.prog > 0) ? 'prog'
              : (pkt.vb.length && drawSampleRoom.vb > 0) ? 'vb'
              : (pkt.va.length && drawSampleRoom.va > 0) ? 'va'
              : (drawSampleRoom.all > 0) ? 'all' : null;
    if (tag && drawSamples.length < NVN_DRAW_SAMPLE_MAX) {
      drawSampleRoom[tag]--;
      drawSamples.push({ tag, ...pkt, ub: pkt.ub.map(({snapshot,...u})=>
        ({...u,...(snapshot?{snapshotVersion:snapshot.version,snapshotBytes:snapshot.bytes.length}:{})})) });
      if (drawSamples.length === 1)
        push('nvd: first packet seq=' + seq + ' prog=0x' + prog.toString(16) +
             ' va=' + nva + ' vb=' + nvb + ' ub=' + pkt.ub.length +
             ' tex=' + ntex + ' indexed=' + indexed + ' count=' + count);
    }
  }
  // Publish credit even when no new draws arrived. A completed asynchronous
  // render may have freed the space that a producer is waiting for.
  // Diagnostic pacing deliberately pauses the consumer during loading.
  if (nvnReplay && !PACE && nxModule._nx_nvn_draw_limit)
    drawStats.waits = nxModule._nx_nvn_draw_limit(drawSeen + nvnReplay.captureRoom(slots)) >>> 0;
}

function texStat(name) {
  const f = nxModule && nxModule[name];
  return typeof f === 'function' ? Number(f()) >>> 0 : -1;
}

/* Full history of registrations with small ids (the boot/UI textures). */
function texRegHistory() {
  const m = nxModule;
  if (!m || typeof m._nx_nvn_tex_small_addr !== 'function') return null;
  const addr = Number(m._nx_nvn_tex_small_addr()) >>> 0;
  const count = Number(m._nx_nvn_tex_small_count()) >>> 0;
  const size = Number(m._nx_nvn_tex_small_size()) >>> 0;
  const cap = Number(m._nx_nvn_tex_small_cap()) >>> 0;
  if (!addr || !count || !size || size < 20) return { count, small: [] };
  const n = Math.min(count, cap);
  const u = new Uint32Array(m.HEAPU8.buffer, addr, (cap * size) / 4);
  const small = new Map();
  for (let i = 0; i < n; i++) {
    const o = (((count - n + i) % cap) * size) / 4;   /* chronological order */
    const id = u[o + 1];
    small.set(id, { seq: u[o], has: u[o + 2], fmt: u[o + 3], w: u[o + 4], h: u[o + 5],
                    tgt: u[o + 6], levels: u[o + 7], tex: u[o + 8],
                    pool: u[o + 10], off: u[o + 12], storage: u[o + 14] });
  }
  return { count, small: [...small.entries()].slice(0, 12), probe: texProbe() };
}

/* Initialize history: invalid descriptors, early allocations, RGB10A2 targets
   and historical loading/UI target copies. These are not swapchain identities. */
function initHistory() {
  const m = nxModule;
  if (!m || typeof m._nx_nvn_init_log_addr !== 'function') return null;
  const addr = Number(m._nx_nvn_init_log_addr()) >>> 0;
  const count = Number(m._nx_nvn_init_log_count()) >>> 0;
  const size = Number(m._nx_nvn_init_log_size()) >>> 0;
  const cap = Number(m._nx_nvn_init_log_cap()) >>> 0;
  if (!addr || !count || !size) return { count };
  const n = Math.min(count, cap);
  const u = new Uint32Array(m.HEAPU8.buffer, addr, (cap * size) / 4);
  const bad = [], win = [], tgt = [], first = [];
  for (let i = 0; i < n; i++) {
    const o = (((count - n + i) % cap) * size) / 4;
    const e = { seq: u[o], st: u[o + 1], fmt: u[o + 2], w: u[o + 3], h: u[o + 4],
                d: u[o + 5], tgt: u[o + 6], lv: u[o + 7],
                pool: u[o + 8], off: u[o + 10], tex: u[o + 12], builder: u[o + 14] };
    if (e.seq < 8) first.push(e);
    if (e.st !== 1) { if (bad.length < 8) bad.push(e); }
    else if (e.fmt === 0x3d) { if (win.length < 8) win.push(e); }
    if ((e.tex === 0x9efe118 || e.tex === 0x9efe150) && tgt.length < 8) tgt.push(e);
  }
  return { count, bad, win, tgt, first };
}

/* Registry state for the ids the loading screens bind (0x200 = the first
   combined texture|sampler handle): status, has_state, format, dimensions. */
function texProbe() {
  const m = nxModule;
  if (!m || typeof m._nx_nvn_tex_desc !== 'function') return null;
  const sc = Number(m._nx_nvn_tex_scratch()) >>> 0;
  if (!sc) return null;
  const ids = [0x200, 0x201, 1, 2, 0x100, 0x300];
  const w = new Uint32Array(m.HEAPU8.buffer, sc, 24);
  const out = [];
  for (const id of ids) {
    const ok = m._nx_nvn_tex_desc(id, 0);
    out.push({ id, ok: !!ok, st: w[22], has: w[2], fmt: w[4], w: w[6], h: w[7],
               tgt: w[5], lv: w[9], tex: w[23] >>> 0, storage: w[0] >>> 0 });
  }
  return out;
}

function stageStats() {
  let vsOnly = 0, psOnly = 0, both = 0, other = 0, bothNoPipe = 0;
  for (const p of shaderPrograms.values()) {
    const hasVs = !!p.stages.vs, hasPs = !!p.stages.ps;
    if (hasVs && hasPs) {
      both++;
      if (!programPipelines.has(p.prog)) bothNoPipe++;
    } else if (hasVs) vsOnly++;
    else if (hasPs) psOnly++;
    else other++;
  }
  return { vsOnly, psOnly, both, other, bothNoPipe };
}

function shaderSnapshot() {
  return { keys: shaderStats.keys, stages: stageStats(), hits: shaderStats.hits,
           misses: shaderStats.misses, compiled: shaderStats.compiled,
           compileFailed: shaderStats.compileFailed,
           pipelines: shaderStats.pipelines,
           pipelineFailed: shaderStats.pipelineFailed,
           pipelineErrors: shaderStats.pipelineErrors,
           programs: shaderPrograms.size,
           queued: shaderQueue.length, manifest: !!shaderManifest,
           manifestError: shaderManifestError, errors: shaderStats.errors,
           records: [...shaderSeen.values()].map((r) => ({ key: r.key, stage: r.stage,
             stageName: r.stageName, prog: r.prog, control: r.control, code: r.code,
             hit: !!r.entry })),
           draws: drawSnapshot(),
           replay: nvnReplay ? { frames: nvnReplay.frames, draws: nvnReplay.draws,
                                 uniforms: nvnReplay.uniforms,
                                 inlineFailures: texStat('_nx_nvn_inline_failures'),
                                 gpuErrors,
                                 pipelineErrors: nvnReplay.pipelineErrors,
                                 convertedVertexStreams: nvnReplay.convertedVertexStreams,
                                 convertedVertices: nvnReplay.convertedVertices,
                                 interpolationLinks: nvnReplay.interpolationLinks,
                                 mixedTargetPipelines: nvnReplay.mixedTargetPipelines,
                                 depthOnlyPasses: nvnReplay.depthOnlyPasses,
                                 depthClears: nvnReplay.depthClears,
                                 compositor: nvnReplay.compositor,
                                 computes: nvnReplay.computes,
                                 computeReadbackErrors: nvnReplay.computeReadbackError || 0,
                                 depthModes: { ...nvnReplay.depthModes },
                                 mergedVertexStreams: nvnReplay.mergedVertexStreams || 0,
                                 aliasedColorSlots: nvnReplay.aliasedColorSlots || 0,
                                 feedbackSnapshots: nvnReplay.feedbackSnapshots || 0,
                                 // Count actual reads from depth attachments separately
                                 // from color conversions and unbound defaults.
                                 depthColorCopies: nvnReplay.depthCopies.copies,
                                 depthAttachmentReads: nvnReplay.depthReads || 0,
                                 bc4Writes: nvnReplay.bc4Writes,
                                 norm16Copies: nvnReplay.norm16CopyCount,
                                 depthFloatCopies: nvnReplay.depthFloatCopyCount || 0,
                                 extendedUniformPackets: drawStats.extendedUb,
                                 wideTexturePackets: drawStats.wideTextures,
                                 textureUnbound: nvnReplay.texUnbound||0,
                                 textureDefaultsUsed: nvnReplay.textureDefaultsUsed||0,
                                 bindingDiagnostics: nvnReplay.bindingDiagnostics,
                                 feedbackDiagnostics: nvnReplay.feedbackDiagnostics,
                                 targetDiagnostics: nvnReplay.targetDiagnostics,
                                 writeDiagnostics: nvnReplay.writeDiagnostics || [],
                                 writeHistory: nvnReplay.writeHistory || [],
                                 textureViewFits: nvnReplay.textureViewFits,
                                 skipped: nvnReplay.skipped, reasons: nvnReplay.reasons,
                                 programMisses: nvnReplay.programMisses,
                                 pending: nvnReplay.pending.length,
                                 captureWaits: drawStats.waits,
                                 captureOverwrites: drawStats.overwritten,
                                 queueStats: nvnReplay.queueStats,
                                 partialBatches: nvnReplay.partialBatches,
                                 shaderTimeouts: nvnReplay.shaderTimeouts,
                                 cached: nvnReplay.pipeCache.size,
                                 textures: nvnReplay.texUploaded,
                                 textureSkips: nvnReplay.texSkipped,
                                 textureCache: nvnReplay.texCache.size,
                                 texRegs: texStat('_nx_nvn_tex_regs'),
                                 texBinds: texStat('_nx_nvn_tex_binds'),
                                 texBindsNz: texStat('_nx_nvn_tex_binds_nz'),
                                 texInitOk: texStat('_nx_nvn_tex_init_ok'),
                                 texInitMissing: texStat('_nx_nvn_tex_init_missing'),
                                 texInitNoDims: texStat('_nx_nvn_tex_init_nodims'),
                                 rtCreated: nvnReplay.rtCreated || 0,
                                 texWrites: nvnReplay.writesSeen || 0,
                                 texWritesApplied: nvnReplay.writesApplied || 0,
                                 texWritten: nvnReplay.texWritten || 0,
                                 texRefreshed: nvnReplay.texRefreshed || 0,
                                 texCopies: nvnReplay.copiesSeen || 0,
                                 texCopiesApplied: nvnReplay.copiesApplied || 0,
                                 rtFail: nvnReplay.rtFail || 0,
                                 rtWhy: nvnReplay.rtWhy || {},
                                 lateNoProg: nvnReplay.lateNoProg || 0,
                                 blits: nvnReplay.blits || 0,
                                 texHistory: texRegHistory(),
                                 initHistory: initHistory(),
                                 last: (nvnReplay.stats && nvnReplay.stats.last) || null } : null };
}

/* ---------- C1: raw NVN call trace ----------
   Every NVN bootstrap entry lands in g_trace (seq, proc index, x0..x5). The
   procedure table carries the names. A frame is the slice between two present
   entries; this summarises one early frame so the replay state list is driven
   by what the guest actually calls. */
const NVN_TRACE_REC = 56;
let nvnTraceSeen = 0;
let nvnTraceInfo = null;
let nvnFrameNo = 0;
let nvnCallList = [];
const nvnFrames = [];
const nvnFrame = { calls: 0, hist: {}, draws: [], binds: {}, textures: [] };

function procName(heap, procBase, procSize, idx) {
  const off = procBase + idx * procSize;
  let s = '';
  for (let i = 0; i < 72 && heap[off + i]; i++) s += String.fromCharCode(heap[off + i]);
  return s;
}

function shortName(n) { return n.replace(/^nvn/, ''); }

function scanNvnTrace() {
  if (!nxModule || typeof nxModule._nx_nvn_trace_count !== 'function') return;
  const heap = nxModule.HEAPU8;
  if (!heap) return;
  const cap = Number(nxModule._nx_nvn_trace_cap());
  const addr = Number(nxModule._nx_nvn_trace_addr());
  const procBase = Number(nxModule._nx_nvn_proc_addr());
  const procSize = Number(nxModule._nx_nvn_proc_size());
  const total = Number(nxModule._nx_nvn_trace_count());
  if (!cap || !addr || !total) return;
  if (total - nvnTraceSeen > cap) nvnTraceSeen = total - cap;   /* host fell behind */
  for (let i = nvnTraceSeen; i < total; i++) {
    const off = addr + (i % cap) * NVN_TRACE_REC;
    const seq = (heap[off] | (heap[off + 1] << 8) | (heap[off + 2] << 16) | (heap[off + 3] << 24)) >>> 0;
    if (!seq) continue;
    const proc = (heap[off + 4] | (heap[off + 5] << 8) | (heap[off + 6] << 16) | (heap[off + 7] << 24)) >>> 0;
    const x = [];
    for (let k = 0; k < 6; k++) {
      const o = off + 8 + k * 8;
      x.push((heap[o] | (heap[o + 1] << 8) | (heap[o + 2] << 16) | (heap[o + 3] << 24)) >>> 0 +
             (heap[o + 4] | (heap[o + 5] << 8) | (heap[o + 6] << 16) | (heap[o + 7] << 24)) * 4294967296);
    }
    const again = (heap[off] | (heap[off + 1] << 8) | (heap[off + 2] << 16) | (heap[off + 3] << 24)) >>> 0;
    if (again !== seq) continue;          /* slot overwritten while reading */
    nvnTraceSeen = i + 1;
    if (!nvnTraceInfo) nvnTraceInfo = { procs: [], presentProc: -1, drawProc: [] };
    const name = procName(heap, procBase, procSize, proc);
    const sname = shortName(name);
    nvnFrame.calls++;
    nvnFrame.hist[sname] = (nvnFrame.hist[sname] || 0) + 1;
    if (nvnFrameNo < 3 && !/Present/.test(sname) && nvnCallList.length < 4000)
      nvnCallList.push({ n: sname, x });          /* full first-frames record */
    if (/Present/.test(sname)) {
      if (nvnFrameNo < 3 && nvnCallList.length > 1) {
        nvnFrames.push({ frame: nvnFrameNo, calls: nvnFrame.calls,
                         list: nvnCallList.slice() });
        nvnCallList = [];
        nvnFrameNo++;
      }
      if (!nvnTraceInfo.firstFrame && nvnFrame.calls > 1) {
        nvnTraceInfo.firstFrame = {
          calls: nvnFrame.calls,
          hist: nvnFrame.hist,
          draws: nvnFrame.draws.slice(0, 24),
          binds: nvnFrame.binds,
          callsList: (nvnFrames[0] && nvnFrames[0].list || []).slice(0, 2000),
        };
        nvnTraceInfo.firstFramePresent = Number(nxModule._nx_nvn_presents());
        const f = nvnTraceInfo.firstFrame;
        push('nvt: first frame ' + f.calls + ' calls, ' + f.draws.length + ' draws, ' +
             'hist=' + Object.entries(f.hist).sort((a, b) => b[1] - a[1])
               .slice(0, 10).map(([k, v]) => k + ':' + v).join(','));
        for (const d of f.draws.slice(0, 12))
          push('nvt: draw ' + d.cmd + ' mode=' + d.mode + ' type=' + d.type +
               ' count=' + d.count + ' idx=0x' + d.idx.toString(16) +
               ' prog=0x' + d.prog.toString(16));
      }
      nvnFrame.calls = 0;
      nvnFrame.hist = {};
      nvnFrame.draws = [];
      nvnFrame.binds = { uniform: 0, texture: 0, storage: 0, program: 0 };
    } else if (/DrawElements|DrawArrays/.test(sname)) {
      nvnFrame.draws.push({ cmd: sname, mode: x[1], type: x[2], count: x[3],
                            idx: x[4], prog: x[5] });
    } else if (/BindUniformBuffer/.test(sname)) {
      nvnFrame.binds.uniform++;
    } else if (/BindTexture/.test(sname)) {
      nvnFrame.binds.texture++;
    } else if (/BindStorageBuffer|BindImage/.test(sname)) {
      nvnFrame.binds.storage++;
    } else if (/BindProgram/.test(sname)) {
      nvnFrame.binds.program++;
    }
  }
  nvnTraceSeen = total;
}

self.onmessage = (e) => {
  if (e.data && e.data.type === 'screen' && e.data.canvas) {
    screenCanvas = e.data.canvas;
    setupGpu();
  } else if (e.data && e.data.type === 'dump') {
    post('find', {id:e.data.id,...guestMemorySnapshot(nxModule,e.data.off,e.data.len)});
  } else if (e.data && e.data.type === 'shader-stats') {
    post('shaders', shaderSnapshot());
    post('nvnframe', { nvn: nvnTraceInfo && nvnTraceInfo.firstFrame || null });
  }
};

/* Emscripten spawns guest threads as nested workers; their console is proxied
   through this worker, but their uncaught errors are not. Surface them so a
   failing guest thread is visible even when the main module keeps running. */
try {
  const BaseWorker = self.Worker;
  self.Worker = function (url, opts) {
    const w = new BaseWorker(url, opts);
    w.addEventListener('error', (e) => push('nested worker error: ' + ((e && (e.message || e.stack)) || e) +
      ' @ ' + ((e && e.filename) || '?') + ':' + ((e && e.lineno) || 0)));
    return w;
  };
} catch (e) { push('worker wrap failed: ' + e); }

try {
  const { default: createNxBotw } = await import('/build/wasm/botw_main.js');
  const m = await createNxBotw({
    locateFile: (p) => '/build/wasm/' + p,
    print: push,
    printErr: push,
    onAbort: (w) => push('ABORT: ' + w),
  });
  push('phase: instantiated');
  nxModule = m;
  {
    const exp = Number(new URLSearchParams(location.search).get('exp') || 0);
    if (exp && typeof m._nx_set_experiments === 'function')
      m._nx_set_experiments(exp);
  }
  // Read-only write provenance is opt-in and configured before guest threads.
  // The bounded physical range covers the late graphics workspace in this build.
  // Guest state and experimental progression switches are independent of tracing.
  if (new URLSearchParams(location.search).get('traceWrites') === '1') {
    const rc = m._nx_write_trace_config(0xed10000, 0x10000); /* TEMP DEBUG: Havok builder pool */
    if (rc !== 0) push('write provenance: configuration failed ' + rc);
    // In this producer frame +0x3c is the saved workspace index (w4).
    // Other PCs retain a raw stack observation, without assigning it meaning.
    const stackRc = m._nx_write_trace_stack_offset(0x3c);
    if (stackRc !== 0) push('write provenance: stack configuration failed ' + stackRc);
  }
  setupGpu();
  loadShaderManifest();
  setInterval(scanShaderRing, 100);
  setInterval(scanNvnTrace, 100);
  setInterval(scanDraws, 200);
  setInterval(pumpShaderQueue, 60);
  m._nx_boot_async();
  const started = Date.now();
  let nextLateStackMs = 180000, lateStackCount = 0;
  const timer = setInterval(() => {
    const running = m._nx_boot_done_flag() === 0;
    const status = m.UTF8ToString(m._nx_status());
    const elapsed = Date.now() - started;
    if (running) sweepPipelines();
    if (running && elapsed > 120000 && !npDiagDone) {
      npDiagDone = true;
      const man = shaderManifest && shaderManifest.shaders;
      let n = 0;
      for (const [prog, p] of shaderPrograms) {
        if (programPipelines.has(prog)) continue;
        const vk = p.stages.vs, pk = p.stages.ps;
        if (!vk || !pk) continue;
        if (shaderCompiled.has(vk) && shaderCompiled.has(pk)) continue;
        const sv = shaderSeen.get(vk), sp = shaderSeen.get(pk);
        const flag = (k, s) => k.slice(0, 8) +
          (shaderCompiled.has(k) ? 'ok' : 'noc') +
          (s ? (s.entry ? 'M' : 'X') : '!seen') +
          (shaderQueue.some((r) => r.key === k) ? 'Q' : '');
        push('npdiag prog=0x' + (prog >>> 0).toString(16) +
             ' vs=' + flag(vk, sv) + ' ps=' + flag(pk, sp) +
             ' man=' + (man && man[vk] ? 'vs' : '-') + (man && man[pk] ? 'ps' : '-'));
        if (++n >= 6) break;
      }
      if (!n) push('npdiag: no program is missing a pipeline for uncompiled keys');
      /* Window/swapchain texture identity: what does the texture registry
         think ids 512/513 (and the plain pool ids) are?  Compare with the
         presented storage logged by [pres] in the guest log. */
      if (typeof nxModule._nx_nvn_tex_desc === 'function') {
        for (const id of [512, 513, 256, 1]) {
          const ok = nxModule._nx_nvn_tex_desc(id, 0);
          const addr = Number(nxModule._nx_nvn_tex_scratch()) >>> 0;
          if (!addr) continue;
          const u = new Uint32Array(nxModule.HEAPU8.buffer, addr, 24);
          const g = u[0] + u[1] * 4294967296;
          push('[texreg] id=' + id + ' ok=' + ok + ' guest=' + g.toString(16) +
               ' ' + u[6] + 'x' + u[7] + ' fmt=0x' + u[4].toString(16) + ' status=' + u[22]);
        }
      }
    }
    if (running && (Math.floor(elapsed / 1000) === 60 || Math.floor(elapsed / 1000) === 120)) {
      m._nx_guest_bt();
      m._nx_guest_threads();
    }
    if (running && TRACE_LATE_STACKS && elapsed >= nextLateStackMs && lateStackCount < 8) {
      nextLateStackMs = elapsed + 30000; lateStackCount++;
      push('diag: late stack ' + lateStackCount + ' elapsedMs=' + elapsed);
      for (const row of threadSnapshots(m)) push('[thread-snapshot] ' + JSON.stringify(row));
      m._nx_guest_bt();
      m._nx_guest_threads();
    }
    if (running && elapsed > 100000 && Math.floor(elapsed / 1000) % 120 === 0) {
      m._nx_svc_hist_dump();
      push('phase: svc hist @' + Math.floor(elapsed / 1000) + 's');
    }
    if (running) push('phase: running ' + status + ' frames=' + m._nx_frames() +
                      ' waits=' + m._nx_frame_waits() +
                      ' pc=0x' + m._nx_guest_pc().toString(16) +
                      ' lr=0x' + m._nx_get_x(30).toString(16) +
                      ' (' + Math.round((Date.now() - started) / 1000) + 's)');
    if (running) {
      const presents = (typeof m._nx_nvn_presents === 'function') ? Number(m._nx_nvn_presents()) : undefined;
      const draws = (typeof m._nx_nvn_draws === 'function') ? Number(m._nx_nvn_draws()) : undefined;
      post('frames', { frames: m._nx_frames(), waits: m._nx_frame_waits(),
                       pc: Number(m._nx_guest_pc()), presents, draws });
      post('shaders', shaderSnapshot());
      post('nvnframe', { nvn: nvnTraceInfo && nvnTraceInfo.firstFrame || null });
    }
    if (!running || Date.now() - started > RUN_LIMIT_MS) {
      clearInterval(timer);
      post('done', { rc: 0, status, running, logs,
                     frames: m._nx_frames(), waits: m._nx_frame_waits(),
                     shaders: shaderSnapshot(),
                     nvn: nvnTraceInfo && nvnTraceInfo.firstFrame || null });
    }
  }, 2000);
} catch (e) {
  post('done', { error: String(e && e.stack || e), logs });
}
