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
    await page.waitForFunction((early) => window.__botwDone === true || (early &&
      ((window.__nxShaders?.replay?.gpuErrors?.count || 0) > 0 ||
       ['pipelineError', 'bindGroup', 'frameError'].some((reason) =>
         (window.__nxShaders?.replay?.reasons?.[reason] || 0) > 0))), stopOnError,
                               { timeout: duration + 60000 });
    const result = await page.evaluate(() => ({ ...(window.__botw ||
      { logs: window.__nxLogs, shaders: window.__nxShaders }), nvnFirstFrame: window.__nxNvn }));
    const logs = (result.logs || []).join('\n');
    fs.writeFileSync(stem + '.log', logs + '\n');
    await page.locator('#screen').screenshot({ path: stem + '.png' });
    const replay = result.shaders?.replay || {};
    const transitions = [...logs.matchAll(/\[wd\].*?steps=(\d+) st=(\d+) d40=(\d+)/g)]
      .map((m) => ({ steps: Number(m[1]), stage: Number(m[2]), task: Number(m[3]) }))
      .filter((x, i, list) => !i || x.stage !== list[i - 1].stage || x.task !== list[i - 1].task);
    const summary = { experiment, duration, elapsedMs: Date.now() - started,
      error: result.error, errors, replay, transitions, nvnFirstFrame: result.nvnFirstFrame,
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
    expect(replay.gpuErrors?.count, JSON.stringify(replay.gpuErrors?.messages)).toBe(0);
    for (const reason of ['pipelineError', 'bindGroup', 'frameError'])
      expect(replay.reasons?.[reason] || 0).toBe(0);
  });
}
