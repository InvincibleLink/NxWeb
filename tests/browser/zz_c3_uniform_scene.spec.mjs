import { test, expect } from '@playwright/test';
import fs from 'node:fs';

// Local evidence only. These bounded runs check upload health, not title-screen
// acceptance. exp23 changes guest state progression and is kept explicit.
const filter = process.env.NXWEB_SCENE_FILTER;
const suffix = process.env.NXWEB_EVIDENCE_SUFFIX || '';
const prefix = process.env.NXWEB_EVIDENCE_PREFIX || '/tmp/nxweb-20261128-c3';
const stopOnError = process.env.NXWEB_SCENE_STOP_ON_ERROR === '1';
const requireTargetDims = process.env.NXWEB_SCENE_REQUIRE_TARGET_DIMS === '1' ||
  process.env.NXWEB_SCENE_REQUIRE_WINDOW_DIMS === '1'; // legacy diagnostic option
const requirePresent = process.env.NXWEB_SCENE_REQUIRE_PRESENT === '1';
const requireLoadProgress = process.env.NXWEB_SCENE_REQUIRE_LOAD_PROGRESS === '1';
const replayErrors = ['pipelineError','bindGroup','frameError','textureWriteDescriptor',
  'textureWriteTarget','textureWriteRegion','textureWriteData','textureWriteError'];
for (const [name, duration, experiment] of [['default', 150000, 0], ['exp23', 300000, 23]]
  .filter(([name]) => !filter || name === filter)
  .map(([name, duration, exp]) => [name, Number(process.env.NXWEB_SCENE_DURATION_MS) || duration, exp])) {
  test(`C3 reflected uniforms in BOTW (${name})`, async ({ page }) => {
    test.setTimeout(duration + 90000);
    const started = Date.now();
    const errors = [];
    page.on('pageerror', (e) => errors.push(String(e)));
    const stem = `${prefix}-${name}${suffix}`;
    await page.goto(`/runtime/web/botw.html?limit=${duration}&exp=${experiment}`);
    await page.waitForFunction(({early,reasons}) => window.__botwDone === true || (early &&
      ((window.__nxShaders?.replay?.gpuErrors?.count || 0) > 0 ||
       reasons.some((reason) =>
         (window.__nxShaders?.replay?.reasons?.[reason] || 0) > 0))), {early:stopOnError,reasons:replayErrors},
                               { timeout: duration + 60000 });
    const result = await page.evaluate(() => ({ ...(window.__botw ||
      { logs: window.__nxLogs, shaders: window.__nxShaders }), nvnFirstFrame: window.__nxNvn }));
    const logs = (result.logs || []).join('\n');
    fs.writeFileSync(stem + '.log', logs + '\n');
    await page.locator('#screen').screenshot({ path: stem + '.png' });
    const replay = result.shaders?.replay || {};
    const presentRows = [...logs.matchAll(/\[pres\] win=(0x[0-9a-f]+) idx=(\d+) tex=(0x[0-9a-f]+) snapshot=(\d+) storage=(0x[0-9a-f]+) (\d+)x(\d+)/g)]
      .map((m) => ({window:Number(m[1]),index:Number(m[2]),texture:Number(m[3]),
        snapshot:Number(m[4]),storage:Number(m[5]),width:Number(m[6]),height:Number(m[7])}));
    const transitions = [...logs.matchAll(/\[wd\].*?steps=(\d+) st=(\d+) d40=(\d+)/g)]
      .map((m) => ({ steps: Number(m[1]), stage: Number(m[2]), task: Number(m[3]) }))
      .filter((x, i, list) => !i || x.stage !== list[i - 1].stage || x.task !== list[i - 1].task);
    const summary = { experiment, duration, elapsedMs: Date.now() - started,
      error: result.error, errors, replay, transitions, presentRows, nvnFirstFrame: result.nvnFirstFrame,
      exclusiveWrites: logs.split('\n').filter((l) => l.includes('[d8x]')),
      uniformNotes: logs.split('\n').filter((l) => l.includes('nvn-replay: uniform')) };
    fs.writeFileSync(stem + '.json', JSON.stringify(summary, null, 2));
    console.log(name, JSON.stringify({ uniforms: replay.uniforms, draws: replay.draws,
                                     transitions, exclusiveWrites: summary.exclusiveWrites }));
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
