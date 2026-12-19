import { test, expect } from '@playwright/test';
import fs from 'node:fs';
import { screenPixels } from './screen-pixels.mjs';

// Local evidence only. These bounded runs check upload health, not title-screen
// acceptance. exp23 changes guest state progression and is kept explicit.
const filter = process.env.NXWEB_SCENE_FILTER;
const suffix = process.env.NXWEB_EVIDENCE_SUFFIX || '';
const prefix = process.env.NXWEB_EVIDENCE_PREFIX || '/tmp/nxweb-20261128-c3';
const stopOnError = process.env.NXWEB_SCENE_STOP_ON_ERROR === '1';
const requireTargetDims = process.env.NXWEB_SCENE_REQUIRE_TARGET_DIMS === '1' ||
  process.env.NXWEB_SCENE_REQUIRE_WINDOW_DIMS === '1'; // legacy diagnostic option
const requireDrawContinuity = process.env.NXWEB_SCENE_REQUIRE_DRAW_CONTINUITY === '1';
const requireWindowProgress = process.env.NXWEB_SCENE_REQUIRE_WINDOW_PROGRESS === '1';
const requirePresent = requireWindowProgress || process.env.NXWEB_SCENE_REQUIRE_PRESENT === '1';
const requireLoadProgress = process.env.NXWEB_SCENE_REQUIRE_LOAD_PROGRESS === '1';
const replayErrors = ['pipelineError','bindGroup','frameError','textureWriteDescriptor',
  'textureWriteTarget','textureWriteRegion','textureWriteData','textureWriteError','vertexConversion'];
const captureHeapEvidence = process.env.NXWEB_SCENE_HEAP_EVIDENCE === '1';
const startupHeapRoot = Number(process.env.NXWEB_SCENE_HEAP_STARTUP_ROOT) || 0;
if(startupHeapRoot&&(!Number.isSafeInteger(startupHeapRoot)||startupHeapRoot<0x1000||startupHeapRoot>0xffffffff||startupHeapRoot%8))
  throw new Error('NXWEB_SCENE_HEAP_STARTUP_ROOT must be an aligned guest VA');
const traceLateStacks = process.env.NXWEB_SCENE_TRACE_STACKS === '1';
// Optional provenance captures writes without changing guest progression.
// Keep it explicit in the URL so the default acceptance path stays untraced.
const traceWrites = process.env.NXWEB_SCENE_TRACE_WRITES === '1';
const stallMs = Number(process.env.NXWEB_SCENE_STOP_ON_STALL_MS) || 0;
// The final canvas can be black during a transition. Keep a bounded
// sequence of actual canvas samples independent of texture readbacks.
const captureScreens = process.env.NXWEB_SCENE_CAPTURE_SCREENS === '1';
const progressInterval = Number(process.env.NXWEB_SCENE_PROGRESS_INTERVAL_MS) || 0;
for (const [name, duration, experiment] of [['default', 150000, 0], ['exp23', 300000, 23]]
  .filter(([name]) => !filter || name === filter)
  .map(([name, duration, exp]) => [name, Number(process.env.NXWEB_SCENE_DURATION_MS) || duration, exp])) {
  test(`C3 reflected uniforms in BOTW (${name})`, async ({ page }) => {
    test.setTimeout(duration + 90000);
    const started = Date.now();
    const errors = [];
    page.on('pageerror', (e) => errors.push(String(e)));
    const stem = `${prefix}-${name}${suffix}`;
    await page.goto(`/runtime/web/botw.html?limit=${duration}&exp=${experiment}${traceLateStacks?'&traceStacks=1':''}${traceWrites?'&traceWrites=1':''}`);
    const progress = [], heapEvidence = [];
    const heapCells = new Set();
    let capturing = false, capture = Promise.resolve(), logCursor = 0;
    let stalled = false, activityKey = '', activityAt = Date.now();
    if (progressInterval > 0) {
      fs.writeFileSync(stem + '.progress.jsonl','');
      fs.writeFileSync(stem + '.trace.log','');
    }
    const timer = progressInterval > 0 ? setInterval(() => {
      if (capturing) return;
      capturing = true;
      capture = page.evaluate((cursor) => {
        const logs = window.__nxLogs || [], r = window.__nxShaders?.replay || {};
        let watchdog = '', mapUnit = '';
        for (let i=logs.length-1;i>=Math.max(0,logs.length-8000);i--) {
          if (!watchdog && logs[i].includes('[wd] steps=')) watchdog=logs[i];
          if (!mapUnit && logs[i].includes('[mu]')) mapUnit=logs[i];
          if (watchdog && mapUnit) break;
        }
        const trace=logs.slice(Math.min(cursor,logs.length)).filter((line)=>
          /\[(?:mu|tg|tx|tx2|bt|thread-snapshot|calc-node|placement-heap|pipeline-state|tex-feedback|tex-write|tex-binding|tex-target|draw-input)\]|\[gt\] thread|\[wd\] steps=/.test(line));
        return {draws:r.draws || 0,gpuErrors:r.gpuErrors?.count || 0,
          // Distinguish capture-ring loss from decoded queue pressure.
          waits:r.captureWaits,norm16Copies:r.norm16Copies,
          frames:r.frames,overwritten:r.captureOverwrites,dropped:r.queueStats?.dropped,
          mixedTargetPipelines:r.mixedTargetPipelines ?? null,
          depthOnlyPasses:r.depthOnlyPasses ?? null,
          mergedVertexStreams:r.mergedVertexStreams ?? null,
          reasons:r.reasons || null,
          writes:r.texWritesApplied || 0,watchdog,mapUnit,trace,logCursor:logs.length};
      },logCursor).then(async({trace,logCursor:next,...r}) => {
        logCursor=next;
        if(captureHeapEvidence&&startupHeapRoot&&!heapCells.has('0x'+startupHeapRoot.toString(16)))
          trace.unshift(`[heap-budget] request startup_u32=1 parent_va=0x${startupHeapRoot.toString(16)}`);
        if(trace.length)fs.appendFileSync(stem+'.trace.log',trace.join('\n')+'\n');
        if(captureHeapEvidence)for(const line of trace){
          const thread=line.match(/\[calc-node\] no-heap .*tls_heap_cell_va=(0x[0-9a-f]+)/);
          const parent=line.match(/\[(?:placement-heap|heap-budget)\] request .*parent_va=(0x[0-9a-f]+)/);
          const match=thread||parent,kind=thread?'thread':'parent-heap';
          if(!match||heapCells.has(match[1])||heapCells.size>=4)continue;
          heapCells.add(match[1]);
          // Read the selected parent heap directly, or the Thread object whose
          // currentHeap cell the producer reads at +0xb0. No guest writes.
          const off=Number(match[1])-(thread?0xb0:0);
          const graph=await page.evaluate(async root=>{
            const queue=[{off:root,depth:0}],seen=new Set(),nodes=[];
            while(queue.length&&nodes.length<24){
              const item=queue.shift();if(seen.has(item.off))continue;seen.add(item.off);
              const dump=await window.__nxDump(item.off,512);nodes.push({...item,dump});
              if(dump.error||item.depth>=2)continue;
              const bytes=Uint8Array.from(dump.hex.match(/../g),x=>parseInt(x,16)),view=new DataView(bytes.buffer);
              for(let i=0;i+8<=bytes.length;i+=8){
                const ptr=view.getBigUint64(i,true);
                if(ptr<0x1000n||ptr>0xffffffffn||ptr%8n)continue;
                const address=Number(ptr);
                if(address>=item.off&&address<item.off+512||seen.has(address))continue;
                if(queue.length<96)queue.push({off:address,depth:item.depth+1,from:item.off,field:i});
              }
            }
            return nodes;
          },off);
          const ancestors=parent?await page.evaluate(async root=>{
            // Heap ABI is inferred from this binary's constructors, not a
            // portable sead layout. Keep raw prefixes for offline verification.
            const heaps=[],seen=new Set(),pending=[];let address=root;
            for(let depth=0;depth<12;depth++){
              while((address<0x1000||seen.has(address))&&pending.length)address=pending.shift();
              if(address<0x1000||seen.has(address))break;
              seen.add(address);
              const dump=await window.__nxDump(address,512);
              const heap={off:address,dump,freeBlocks:[],children:[]};heaps.push(heap);
              if(dump.error)break;
              const bytes=Uint8Array.from(dump.hex.match(/../g),x=>parseInt(x,16));
              const view=new DataView(bytes.buffer),u64=i=>view.getBigUint64(i,true);
              // ExpHeap's free-list node offset is stored at +0xf4. Read each
              // block header only; never walk user allocation payloads.
              const sentinel=address+0xe0,offset=view.getInt32(0xf4,true);
              let node=Number(u64(0xe8));const blocks=new Set();
              for(let n=0;u64(0)===0x3bb3cf8n&&n<32&&node!==sentinel&&node>=0x1000&&node<=0xffffffff&&!blocks.has(node);n++){
                blocks.add(node);const block=node-offset;
                if(!Number.isSafeInteger(block)||block<0x1000||block>0xffffffff)break;
                const raw=await window.__nxDump(block,32);heap.freeBlocks.push({off:block,dump:raw});
                if(raw.error||offset<0||offset+16>32)break;
                const b=Uint8Array.from(raw.hex.match(/../g),x=>parseInt(x,16));
                node=Number(new DataView(b.buffer).getBigUint64(offset+8,true));
              }
              const childOffset=view.getInt32(0x64,true),childSentinel=address+0x50;
              node=Number(u64(0x58));const children=new Set();
              for(let n=0;childOffset===0x68&&n<32&&node!==childSentinel&&node>=0x1000&&node<=0xffffffff&&!children.has(node);n++){
                children.add(node);const child=node-childOffset;
                const raw=await window.__nxDump(child,128);heap.children.push({off:child,dump:raw});
                if(raw.error)break;
                const b=Uint8Array.from(raw.hex.match(/../g),x=>parseInt(x,16));
                const childView=new DataView(b.buffer);
                // After ancestors, inspect large sibling reservations too.
                // The shared twelve-heap bound still limits all traversal.
                if(childView.getBigUint64(0x40,true)>0x2000000n&&!seen.has(child)&&pending.length<32)pending.push(child);
                node=Number(childView.getBigUint64(childOffset+8,true));
              }
              const next=u64(8);if(next>0xffffffffn||next%8n)break;address=Number(next);
            }
            return heaps;
          },off):[];
          const dump=graph[0]?.dump||{error:'no graph root'};
          const evidence={kind,line,off,dump,graph,ancestors};heapEvidence.push(evidence);
          fs.writeFileSync(stem+'.heap.json',JSON.stringify(heapEvidence,null,2));
          console.log('heap evidence',JSON.stringify({cell:match[1],off,len:dump.len,error:dump.error}));
        }

        const row={elapsedMs:Date.now()-started,...r};progress.push(row);
        fs.appendFileSync(stem+'.progress.jsonl',JSON.stringify(row)+'\n');
        console.log('progress',JSON.stringify(row));
        if (captureScreens && r.draws >= 100000 && progress.length <= 60)
          await page.locator('#screen').screenshot({path:stem+'-'+row.elapsedMs+'.png'});
        if (stallMs && r.watchdog) {
          // CPU steps advance even when a guest job spins without presenting.
          // Keep loading transitions and guest submissions as independent
          // signs of progress while replay catches up with the guest.
          const counters=r.watchdog.match(/\b(?:st|d40|draws|presents|clears)=\d+/g);
          const key=[...(counters || []),r.draws,r.writes].join(':');
          if (key!==activityKey) {activityKey=key;activityAt=Date.now();}
          else if (Date.now()-activityAt>=stallMs) {
            stalled=true;await page.evaluate(()=>{window.__nxSceneStalled=true;});
          }
        }
      }).catch((e) => errors.push('progress snapshot: '+String(e)))
        .finally(() => {capturing=false;});
    }, Math.max(1000,progressInterval)) : null;
    try {
      await page.waitForFunction(({early,reasons}) => window.__botwDone === true || window.__nxSceneStalled === true || (early &&
        ((window.__nxShaders?.replay?.gpuErrors?.count || 0) > 0 ||
         reasons.some((reason) =>
           (window.__nxShaders?.replay?.reasons?.[reason] || 0) > 0))), {early:stopOnError,reasons:replayErrors},
                                 { timeout: duration + 60000 });
    } finally {
      if (timer) clearInterval(timer);
      await capture;
    }
    const result = await page.evaluate(() => ({ ...(window.__botw ||
      { logs: window.__nxLogs, shaders: window.__nxShaders }), nvnFirstFrame: window.__nxNvn }));
    const logs = (result.logs || []).join('\n');
    fs.writeFileSync(stem + '.log', logs + '\n');
    const png = await page.locator('#screen').screenshot({ path: stem + '.png' });
    // A successful intermediate probe cannot certify the final canvas.
    const finalScreen = requireWindowProgress ? await screenPixels(page, png) : undefined;
    const replay = result.shaders?.replay || {};
    const presentRows = [...logs.matchAll(/\[pres\] win=(0x[0-9a-f]+) idx=(\d+) tex=(0x[0-9a-f]+) snapshot=(\d+) storage=(0x[0-9a-f]+) (\d+)x(\d+)/g)]
      .map((m) => ({window:Number(m[1]),index:Number(m[2]),texture:Number(m[3]),
        snapshot:Number(m[4]),storage:Number(m[5]),width:Number(m[6]),height:Number(m[7])}));
    const transitions = [...logs.matchAll(/\[wd\].*?steps=(\d+) st=(\d+) d40=(\d+)/g)]
      .map((m) => ({ steps: Number(m[1]), stage: Number(m[2]), task: Number(m[3]) }))
      .filter((x, i, list) => !i || x.stage !== list[i - 1].stage || x.task !== list[i - 1].task);
    // Pair a readback only with the actual window writer of that replay
    // frame. A nonzero offscreen texture or repeated frame is insufficient.
    const writers = new Map();
    const windowPixels = [];
    for (const line of result.logs || []) {
      const writer = /\[window-pass\] storage_va=(0x[\da-f]+) replay_frame_u32=(\d+) guest_frame_u32=(\d+) serial_u32=\d+ draws_u32=([1-9]\d*)/.exec(line);
      if (writer && presentRows.some(row => row.storage === Number(writer[1])))
        writers.set(Number(writer[2]), Number(writer[3]));
      const read = /nvn-replay: target \d+x\d+ non-black ([\d.]+)% max (\d+) @frame (\d+)/.exec(line);
      if (read && writers.has(Number(read[3]))) {
        windowPixels.push({frame:Number(read[3]),guestFrame:writers.get(Number(read[3])),
          percent:Number(read[1]),max:Number(read[2])});
      }
    }
    const summary = { experiment, duration, windowPixels, finalScreen, elapsedMs: Date.now() - started, stalled,
      error: result.error, errors, replay, transitions, presentRows, progress, nvnFirstFrame: result.nvnFirstFrame,
      exclusiveWrites: logs.split('\n').filter((l) => l.includes('[d8x]')),
      heapEvidence,
      uniformNotes: logs.split('\n').filter((l) => l.includes('nvn-replay: uniform')) };
    fs.writeFileSync(stem + '.json', JSON.stringify(summary, null, 2));
    console.log(name, JSON.stringify({ uniforms: replay.uniforms, draws: replay.draws,
                                     transitions, exclusiveWrites: summary.exclusiveWrites }));
    expect(stalled,'scene activity unchanged beyond optional stall limit').toBe(false);
    expect(errors).toEqual([]);
    expect(result.error || '').toBe('');
    expect(logs).not.toMatch(/unlifted target|guest memory fault|ABORT|RuntimeError/);
    expect(logs).not.toMatch(/webgpu device lost|webgpu setup failed|nested worker error/);
    expect(replay.draws).toBeGreaterThan(0);
    expect(replay.uniforms?.bound).toBeGreaterThan(0);
    expect(replay.uniforms?.uploadFailed).toBe(0);
    if (requireTargetDims) {
      const targets = replay.initHistory?.tgt || [];
      expect(targets.length, 'tracked target initialization evidence').toBeGreaterThan(0);
      for (const texture of targets) {
        expect(texture.st).toBe(1);
        expect(texture.w).toBeGreaterThan(0);
        expect(texture.h).toBeGreaterThan(0);
      }
    }
    if (requirePresent) {
      expect(presentRows.length, 'real window present evidence').toBeGreaterThan(0);
      expect(logs).not.toMatch(/\[pres\] invalid/);
      const builders = new Map(), pools = new Map(), identities = new Map();
      for (const call of result.nvnFirstFrame?.callsList || []) {
        if (call.n === 'MemoryPoolBuilderSetStorage') builders.set(call.x[0],call.x[1]);
        if (call.n === 'MemoryPoolInitialize') pools.set(call.x[0],builders.get(call.x[1]));
      }
      for (const row of presentRows) {
        const init = replay.initHistory?.first?.find((t) => t.tex === row.texture);
        expect(init, 'present object must match a recorded early texture').toBeTruthy();
        expect(pools.has(init.pool)).toBe(true);
        expect(row.storage).toBe(pools.get(init.pool) + init.off);
        expect([row.width,row.height]).toEqual([init.w,init.h]);
        const key = row.window + ':' + row.index;
        if (identities.has(key)) expect(row).toEqual(identities.get(key));
        else identities.set(key,row);
      }
    }
    if (requireDrawContinuity) {
      // A missing producer export must not make a lossless run look verified.
      expect(replay.captureWaits, 'draw credit feedback enabled').toBeGreaterThanOrEqual(0);
      expect(replay.captureOverwrites, 'capture ring overwrites').toBe(0);
      expect(replay.queueStats?.dropped, 'decoded packet evictions').toBe(0);
      expect(logs).not.toContain('[draw-ring] replay timeout');
    }
    if (requireWindowProgress) {
      // This gate tests activity and pixels, not recognition of a scene.
      const visible = windowPixels.filter(row => row.max > 0 && row.percent > 0);
      expect(visible.length, 'non-black window samples').toBeGreaterThan(1);
      expect(visible.at(-1).guestFrame).toBeGreaterThan(visible[0].guestFrame);
      expect(finalScreen.nonBlack, 'final canvas must not be entirely black').toBeGreaterThan(0);
      expect(windowPixels.at(-1).max, 'last sampled window must remain non-black').toBeGreaterThan(0);
    }
    expect(replay.inlineFailures || 0).toBe(0);
    expect(replay.gpuErrors?.count, JSON.stringify(replay.gpuErrors?.messages)).toBe(0);
    for (const reason of replayErrors)
      expect(replay.reasons?.[reason] || 0).toBe(0);
    if (requireLoadProgress) {
      expect(experiment, 'load progression acceptance requires default guest state').toBe(0);
      expect(transitions.some((t) => t.stage > 4),
             'default loading must advance beyond the stage 4 gate').toBe(true);
    }
  });
}
