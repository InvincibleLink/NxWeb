import { test, expect } from '@playwright/test';
import { readDrawTextures } from '../../runtime/web/nvn-draw.js';
import { NvnReplayer } from '../../runtime/web/nvn-replay.js';

test('each skipped program counts once at its current shader readiness', () => {
  // The shader ring can arrive after the first draw. Later registration
  // must not retroactively attribute the first miss to a missing file.
  const stages = {}, programs = new Map(), compiled = new Map(), shaders = {};
  const replay = new NvnReplayer({ programs, compiled, pipelines: new Map(),
    getManifest: () => ({ shaders }) });
  const draw = () => replay.pipelineFor({ prog: 7 }, {});
  draw();
  programs.set(7, { stages });
  stages.ps = 'fragment';
  draw();
  stages.vs = 'vertex';
  draw();
  // A present manifest entry does not guarantee successful compilation.
  // Distinguish that case from both keys ready but no linked pair.
  shaders.fragment = shaders.vertex = {};
  draw();
  compiled.set('vertex', {});
  compiled.set('fragment', {});
  draw();
  expect(replay.reasons.noProgram).toBe(5);
  expect(replay.programMisses).toEqual({ unregistered: 1, incomplete: 1,
    uncached: 1, uncompiled: 1, unpaired: 1 });
});

// These tests exercise the worker's actual packet decoder and queue with no
// live guest. Keep offsets independent of the decoder to detect ABI drift.
function texturePacket(size, slots) {
  // Use a nonzero ring base so the fixture also detects absolute offsets.
  // The view ends at the slot boundary, without spare bytes for overreads.
  const base = 64;
  const dv = new DataView(new ArrayBuffer(base + size));
  for (const slot of slots) {
    // A nonzero high word checks the handle width. Distinct serials catch
    // indexing by compacted position instead of the original sparse slot.
    dv.setBigUint64(base + 904 + slot * 8, 0x100000001n + BigInt(slot), true);
    if (size >= 2168) dv.setUint32(base + 1784 + slot * 4, 200 + slot, true);
  }
  return readDrawTextures(dv, base, size, (offset) => Number(dv.getBigUint64(offset, true)));
}

test('draw textures retain sparse fragment and final stage bindings beyond eight', () => {
  // The ninth nonzero binding is the fragment shader's slot 2.
  // The final physical slot makes off-by-one errors observable too.
  const sparse = texturePacket(2168, [0, 1, 2, 3, 4, 5, 6, 7, 18, 95]);
  expect(sparse).toHaveLength(10);
  expect(sparse[8]).toEqual({ stage: 1, idx: 2, handle: 0x100000013, serial: 218 });
  expect(sparse[9]).toEqual({ stage: 5, idx: 15, handle: 0x100000060, serial: 295 });
  // All six stages may be full. An empty table must stay empty.
  expect(texturePacket(2168, Array.from({length: 96}, (_, i) => i))).toHaveLength(96);
  expect(texturePacket(2168, [])).toEqual([]);
  // End the buffer at the old ABI boundary so any serial read throws.
  expect(texturePacket(1784, [95])).toEqual([{ stage: 5, idx: 15, handle: 0x100000060, serial: 0 }]);
});

test('combined texture slots 16 to 31 keep stage, handle and snapshot across the packet extension', () => {
  // Simulate a fragment cube in slot 16 plus the last compute slot.
  // A legacy packet stops exactly before the first high handle.
  const base = 64, size = 4344;
  const dv = new DataView(new ArrayBuffer(base + size));
  for (const slot of [16, 95]) {
    dv.setBigUint64(base + 3192 + slot * 8, 0x100000000n + BigInt(slot), true);
    dv.setUint32(base + 3960 + slot * 4, 100 + slot, true);
  }
  const decode = bytes => readDrawTextures(dv, base, bytes, off => Number(dv.getBigUint64(off, true)));
  expect(decode(3192)).toEqual([]);
  expect(decode(size - 1)).toEqual([]);
  expect(decode(size)).toEqual([
    { stage: 1, idx: 16, handle: 0x100000010, serial: 116 },
    { stage: 5, idx: 31, handle: 0x10000005f, serial: 195 },
  ]);
});

// Isolate scheduling from shader compilation. The real frame grouping and
// render loop run, but pass encoding only records the order of draw calls.
function replayQueue() {
  const drawn = [], logs = [];
  const pass = { setViewport() {}, end() {} };
  const device = { createCommandEncoder: () => ({ beginRenderPass: () => pass, finish() {} }),
                   queue: { submit() {} } };
  // Only attachment-free passes are needed here. A stub canvas lets the
  // test count each draw without triggering the window readback machinery.
  const gpu = { device, ctx: { getCurrentTexture: () => ({ createView() {} }) } };
  const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => ({}), push: s => logs.push(s) });
  // Returning a pipeline for every packet isolates frame-boundary errors
  // from deferrals caused by the independent pipeline compilation budget.
  replay.pipelineFor = async () => ({});
  replay.drawPacket = (_, item) => drawn.push(item.p.seq);
  let seq = 0;
  // Use contiguous sequence numbers to detect both gaps and duplicate replay.
  const add = (frame, n) => {
    for (let i = 0; i < n; i++) replay.enqueue({ seq: ++seq, frame, prog: 1, count: 3 });
  };
  // Match one worker animation tick. Never manually slice the queue here,
  // since the lookahead needed to detect a closed frame lives in the worker path.
  const tick = () => replay.renderPending([0, 0, 0, 1]);
  return { replay, add, tick, drawn, logs };
}

test('closed frames at and above the tick budget drain once without consuming the open tail', async () => {
  const { replay, add, tick, drawn } = replayQueue();
  // The 512th packet alone does not tell the worker whether a frame is done.
  add(1, 512);
  await tick();
  expect(drawn).toEqual([]);
  // A following packet closes frame 1 exactly at the normal budget.
  // Frame 3 closes the oversized frame but is itself still recording.
  add(2, 700);
  add(3, 1);
  await tick();
  expect(drawn).toHaveLength(512);
  // The next frame spans more than one old splice. The last draw must survive.
  await tick();
  await tick();
  // One extra idle tick must neither present the open tail nor replay frame 2.
  // Compare all sequence IDs so an equal number of gaps and duplicates fails.
  expect(drawn).toEqual(Array.from({length: 1212}, (_, i) => i + 1));
  expect(replay.pending.map(p => p.seq)).toEqual([1213]);
  expect(replay.queueStats).toEqual({ oversized: 1, maxBatch: 700, dropped: 0 });
});

test('a large scene frame retains its first pass through the next capture burst', async () => {
  const { replay, add, tick, drawn } = replayQueue();
  // The producer can publish another complete ring between worker ticks.
  // The first packet of that burst closes the preceding multi-pass frame.
  add(7, 5300);
  await tick();
  expect(drawn).toHaveLength(0);
  add(8, 2048);
  await tick();
  expect(replay.queueStats.dropped).toBe(0);
  expect(drawn).toEqual(Array.from({length: 5300}, (_, i) => i + 1));
  expect(replay.pending).toHaveLength(2048);
  expect(replay.pending[0].seq).toBe(5301);
});

test('batch ends at a complete frame and bounded queue losses remain visible', async () => {
  const { replay, add, tick, drawn, logs } = replayQueue();
  // The budget falls partway through frame 3. Keep that whole frame pending.
  replay.maxDraws = 4;
  add(1, 2); add(2, 1); add(3, 2); add(4, 1);
  await tick();
  expect(drawn).toEqual([1, 2, 3]);
  expect(replay.pending.map(p => p.seq)).toEqual([4, 5, 6]);
  // Overflow at enqueue and at retry must both be counted. Log once only.
  // Model two arrivals while the GPU pipeline is compiling, followed by
  // one previously deferred packet taking priority over the newest entry.
  replay.pendingMax = 3;
  add(4, 2);
  replay.prependPending([{seq: 0, frame: 2}]);
  expect(replay.queueStats.dropped).toBe(3);
  expect(replay.pending).toHaveLength(3);
  expect(logs.filter(s => s.includes('overflow'))).toHaveLength(1);
});

test('independent layouts compile together and submit in packet order', async () => {
  const { replay, add, drawn, tick } = replayQueue();
  const starts = [], finish = [];
  // Hold every compiler completion until the whole batch has been offered.
  // A serial await would let only the first layout reach the compiler.
  replay.pipelineFor = p => new Promise(resolve => {
    starts.push(p.seq);
    finish.push(() => resolve({}));
  });
  add(1, 3);
  add(2, 1);
  const batch = tick();
  expect(starts).toEqual([1, 2, 3]);
  expect(drawn).toEqual([]);
  // The last layout can be ready first. Only guest order is observable.
  for (const resolve of finish.reverse()) resolve();
  await batch;
  expect(drawn).toEqual([1, 2, 3]);
  expect(replay.pending.map(p => p.seq)).toEqual([4]);
});

test('duplicate layouts share an in-flight compilation and one budget slot', async ({ page }) => {
  await page.goto('/health');
  const result = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    // Keep both packet requests in the same JS turn, before WebGPU can
    // resolve the first request. A second budget charge would split the pass.
    const replay = new NvnReplayer({ getGpu: () => ({device, format: 'rgba8unorm'}),
      pipelines: new Map([[1, {vs: 'v', ps: 'p'}]]),
      compiled: new Map([
        ['v', {code: '@vertex fn main() -> @builtin(position) vec4f {return vec4f(0.,0.,0.,1.);}'}],
        ['p', {code: '@fragment fn main() -> @location(0) vec4f {return vec4f(1.);}'}],
      ]) });
    const packet = {prog: 1, prim: 4, va: [], vs: []};
    const budget = {left: 1};
    const pair = await Promise.all([replay.pipelineFor(packet, budget), replay.pipelineFor(packet, budget)]);
    device.destroy();
    return {shared: !!pair[0] && pair[0] === pair[1], left: budget.left, skipped: replay.skipped};
  });
  expect(result).toEqual({shared: true, left: 0, skipped: 0});
});

test('capture credit protects deferred packets without blocking the frame boundary', async () => {
  const { replay, add, tick, drawn } = replayQueue();
  replay.pendingMax = 6;
  // A ring can be smaller than the remaining replay space.
  expect(replay.captureRoom(2)).toBe(2);
  add(1, 4);
  add(2, 2);
  expect(replay.captureRoom(8)).toBe(0);
  let resolveFirst;
  replay.pipelineFor = (p, budget) => {
    if (p.seq === 1) return new Promise(resolve => { resolveFirst = resolve; });
    budget.blocked = true;
    return null;
  };
  const batch = tick();
  // Moving the batch out of pending does not grant the producer space
  // until the retry tail is known and the first packet has been submitted.
  expect(replay.captureRoom(8)).toBe(0);
  resolveFirst({});
  await batch;
  expect(drawn).toEqual([1]);
  expect(replay.captureRoom(8)).toBe(1);
  add(2, 1);
  expect(replay.pending.map(p => p.seq)).toEqual([2,3,4,5,6,7]);
  expect(replay.queueStats.dropped).toBe(0);
  // No lookahead credit before the partial batch frees real space.
  const full = replayQueue();
  full.replay.pendingMax = 3;
  full.add(7, 3);
  expect(full.replay.captureRoom(8)).toBe(0);
  await full.tick();
  expect(full.replay.captureRoom(8)).toBe(1);
});

test('budget deferral keeps draw order and attachment loads inside one frame', async () => {
  const drawn = [], loads = [];
  const view = {};
  const entry = { tex: { dimension: '2d' }, format: 'rgba8unorm', width: 2, height: 2 };
  const beginRenderPass = (desc) => {
    loads.push(desc.colorAttachments[0].loadOp);
    return { setViewport() {}, end() {} };
  };
  const device = {
    createCommandEncoder: () => ({ beginRenderPass, finish() {} }),
    queue: { submit() {} },
  };
  const replay = new NvnReplayer({ getGpu: () => ({ device }), getModule: () => ({}), push() {} });
  // Deny the ninth new layout, matching the per-tick budget boundary.
  replay.pipelineFor = async (_, budget) => {
    if (budget.left <= 0) { budget.blocked = true; return null; }
    budget.left--;
    return {};
  };
  replay.targetTexture = () => entry;
  replay.attachmentView = () => view;
  replay.targetSlots = () => [1];
  replay.textureDesc = () => ({ guest: 1, width: 2, height: 2, format: 0x25,
                                target: 1, levels: 1, view: { baseLevel: 0, minLayer: 0 } });
  replay.sampledView = (base) => base;
  replay.blitToCanvas = () => {};
  replay.drawPacket = (_, item) => drawn.push(item.p.seq);
  const packets = Array.from({ length: 10 }, (_, i) => ({
    seq: i + 1, frame: 1, prog: 1, count: 3, prim: 4, rtsnap: [1], depthsnap: 0,
  }));
  await replay.render(packets, [0, 0, 0, 1], true);
  expect(drawn).toEqual([1, 2, 3, 4, 5, 6, 7, 8]);
  expect(replay.pending.map((p) => p.seq)).toEqual([9, 10]);
  const tail = replay.pending.splice(0);
  await replay.render(tail, [0, 0, 0, 1], true);
  expect(drawn).toEqual([1, 2, 3, 4, 5, 6, 7, 8, 9, 10]);
  expect(loads).toEqual(['clear', 'load']);
  expect(replay.pending).toEqual([]);

  // A recording frame under queue pressure must preserve the same
  // attachment across submissions, without displaying an unfinished pass.
  let presents = 0;
  replay.blitToCanvas = () => { presents++; };
  replay.pendingMax = 4;
  const tick = () => replay.renderPending([0, 0, 0, 1]);
  for (const packet of packets.slice(0, 4)) replay.enqueue({ ...packet, frame: 2 });
  await tick();
  expect(presents).toBe(0);
  expect(replay.frameTouched.has(2)).toBe(true);
  replay.enqueue({ ...packets[4], frame: 3 });
  await tick();
  expect(presents).toBe(1);
  expect(loads.slice(2)).toEqual(['clear', 'load']);
  expect(replay.frameTouched.has(2)).toBe(false);
});

test('window receives the ninth texture binding from the 513th draw', async ({ page }) => {
  await page.goto('/health');
  // The earlier tests isolate packet identity and scheduling. Here both
  // must agree with actual shader reflection, bind groups and presentation.
  // Keep the input independent of local game files and shader manifests.
  const result = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const { readDrawTextures } = await import('/runtime/web/nvn-draw.js');
    const device = await (await navigator.gpu.requestAdapter()).requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', e => errors.push(e.error.message));
    // Use a readable canvas substitute. The window attachment is a different
    // allocation, so this checks the production explicit-present blit as well.
    const format = 'rgba8unorm';
    const canvas = device.createTexture({ size: [1, 1], format,
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
    const gpu = { device, format, canvasW: 1, canvasH: 1, ctx: { getCurrentTexture: () => canvas } };
    // The snapshot is resolved independently of the pass's sampled views.
    // Matching the serial without matching storage must not select an image.
    const mod = { HEAPU8: new Uint8Array(65536),
      _nx_nvn_present_storage_lo: () => 4096, _nx_nvn_present_snapshot: () => 1 };
    // The only shader input is fragment slot 2. Use textureLoad to avoid
    // involving sampler filtering or guest vertex memory in this regression.
    const vs = `@vertex fn main(@builtin(vertex_index) i:u32) -> @builtin(position) vec4<f32> {
      let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
      return vec4(p[i],0.,1.); }`;
    const ps = `@group(0) @binding(0) var image:texture_2d<f32>;
      @fragment fn main() -> @location(0) vec4<f32> { return textureLoad(image,vec2<i32>(0),0); }`;
    // Binding 0 in WGSL maps to slot 2 in the guest. The preceding vertex
    // slots deliberately have the same indices as some fragment slots.
    // Looking up by binding order or by index alone would select red.
    const replay = new NvnReplayer({ getGpu: () => gpu, getModule: () => mod,
      getManifest: () => ({ shaders: { p: { resources: [{ binding: 0, old_binding: 1, texture_slot: 2 }] } } }),
      pipelines: new Map([[1, { vs: 'v', ps: 'p' }]]),
      compiled: new Map([['v', { code: vs }], ['p', { code: ps }]]) });
    // Regular samples still need their writer after the dense diagnostic
    // budget is exhausted. Simulate a long run at the next 120-frame tick.
    const logs = [];
    replay.push = line => logs.push(line);
    replay.windowSamples = 64;
    replay.frames = 119;
    // Serial 1 is the window. Serial 2 stays red. Only the final draw in
    // the closed frame samples serial 3, which is green.
    replay.textureDesc = (_, serial) => ({ guest: 4096 * serial, width: 1, height: 1,
      target: 1, depth: 1, format: 0x25, levels: 1, samples: 1, view: {} });
    for (const [serial, pixel] of [[2, [255, 0, 0, 255]], [3, [0, 255, 0, 255]]]) {
      const texture = replay.targetTexture(device, serial).tex;
      device.queue.writeTexture({ texture }, new Uint8Array(pixel), {}, [1, 1]);
    }
    // Hold handles constant while changing the serial. Eight earlier vertex
    // slots and an empty fragment prefix exercise sparse binding retention.
    // Populate the handle and snapshot arrays independently. Using a small
    // handle here makes an accidental handle-as-serial lookup observable.
    const bindings = serial => {
      const dv = new DataView(new ArrayBuffer(2168));
      for (const slot of [0, 1, 2, 3, 4, 5, 6, 7, 18]) {
        dv.setUint32(904 + slot * 8, slot + 1, true);
        dv.setUint32(1784 + slot * 4, slot === 18 ? serial : 2, true);
      }
      return readDrawTextures(dv, 0, dv.byteLength, off => Number(dv.getBigUint64(off, true)));
    };
    // Use an attachment distinct from the input so no feedback copy can
    // influence the expected result. Vertex indices generate the triangle.
    const packet = { prog: 1, prim: 4, count: 3, frame: 7, tex: bindings(2),
      va: [], vs: [], vb: [], ub: [], vp: [], sc: [], rtsnap: [1], depthsnap: 0 };
    for (let i = 0; i < 512; i++) replay.enqueue(packet);
    replay.enqueue({ ...packet, tex: bindings(3) });
    // The open frame returns to red. Rendering it too soon would hide green.
    replay.enqueue({ ...packet, frame: 8 });
    await replay.renderPending([0, 0, 0, 1]);
    // Copy after submission and await the mapping before inspecting errors.
    // A single padded row avoids relying on canvas screenshot timing.
    const buffer = device.createBuffer({ size: 256, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({ texture: canvas }, { buffer, bytesPerRow: 256 }, [1, 1]);
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    // Copy before unmapping and release every texture owned by the fixture.
    const pixel = [...new Uint8Array(buffer.getMappedRange(), 0, 4)];
    const writer = replay.targetWriters.get(replay.targetTexture(device, 1).tex);
    buffer.unmap(); buffer.destroy(); canvas.destroy();
    for (const entry of replay.store.values()) entry.tex.destroy();
    device.destroy();
    return { pixel, errors, writer, logs, reasons: replay.reasons, defaults: replay.textureDefaultsUsed || 0 };
  });
  // A valid but incorrect fallback texture would still pass GPU validation.
  // Require the expected window writer and exact pixel, with no substitutions.
  expect(result.errors).toEqual([]);
  expect(result.reasons).toEqual({});
  expect(result.defaults).toBe(0);
  expect(result.logs.some(line => line.includes('replay_frame_u32=120 guest_frame_u32=7'))).toBe(true);
  expect(result.writer).toEqual({ frame: 7, serial: 1, draws: 513 });
  expect(result.pixel).toEqual([0, 255, 0, 255]);
});

test('a single recording frame can exceed the queue without evicting its first passes', async () => {
  const { replay, add, tick, drawn } = replayQueue();
  // Fill the actual limit. A producer respecting credit cannot publish a
  // frame boundary until replay consumes part of the recording frame.
  add(12, 8192);
  await tick();
  expect(replay.frames).toBe(0);
  expect(replay.captureRoom(2048)).toBe(2048);
  add(12, 465);
  add(13, 1);
  await tick();
  expect(replay.frames).toBe(1);
  expect(replay.queueStats.dropped).toBe(0);
  expect(replay.pending.map(p => p.seq)).toEqual([8658]);
  expect(drawn).toEqual(Array.from({ length: 8657 }, (_, i) => i + 1));
});

test('scheduled replay waits for registered shader compilation before consuming the frame', async () => {
  const { replay, add, tick, drawn } = replayQueue();
  // A draw can be visible before the worker's periodic shader scan.
  // Registration is synchronous but the WGSL fetch completes later.
  replay.pipelines = new Map();
  let scans = 0;
  replay.refreshPrograms = () => { scans++; };
  replay.programPending = prog => prog === 1 && !replay.pipelines.has(prog);
  add(1, 2);
  add(2, 1);
  await tick();
  expect(scans).toBe(1);
  expect(drawn).toEqual([]);
  expect(replay.pending.map(p => p.seq)).toEqual([1, 2, 3]);
  replay.pipelines.set(1, { vs: 'v', ps: 'p' });
  await tick();
  expect(drawn).toEqual([1, 2]);
  // Missing or failed keys have no compilation to wait for.
  replay.pipelines.clear();
  replay.programPending = () => false;
  add(3, 1);
  await tick();
  expect(drawn).toEqual([1, 2, 3]);

  // Expire the deadline deterministically. A stuck fetch cannot hold
  // the producer indefinitely or turn into a silent queue eviction.
  replay.programPending = () => true;
  add(4, 1);
  await tick();
  replay.shaderDeadline = -1;
  await tick();
  expect(replay.shaderTimeouts).toBe(1);
  expect(drawn).toEqual([1, 2, 3, 4]);
  expect(replay.queueStats.dropped).toBe(0);
});
