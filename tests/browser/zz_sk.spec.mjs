import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG spec: shader-key capture ring -> offline WGSL manifest resolution.
test('shader keys resolve against the offline cache', async ({ page }) => {
  test.setTimeout(1_200_000);
  const keep = /shader-cache:|\[nvns\]|phase:|ABORT|Aborted|guest memory fault|nvn-replay|\[hack\]|\[tb\]|\[dw\]|\[sw\]|\[hack2\]|\[s5\]|\[ww\]|\[qw2\]|\[sh\]|\[t11\]|\[hack3\]|\[lp\]|\[d8\]|\[g12\]|\[req\]|\[seq\]|\[d40x\]|\[sk2\]|\[wf2\]|\[gt\]|\[bt\]|\[stall\]|\[wd\]|\[ring\]|\[job\]|\[dlg\]|\[wk\]|\[wks\]|\[sg\]|\[sgs\]|\[wkr\]|\[evw\]|\[evs\]|\[evd\]|\[lev\]|\[mq\]|\[fl9\]|\[regd\]|\[mgq\]|\[rq2\]|\[ldr\]|\[ts\]|\[q1w\]|\[q1s\]|\[run\]|\[cmd\]|\[wait\]|\[enq\]|\[jw\]|\[fs\]|\[loader\]|\[applet\]|\[ipc\]|^\[/;
  page.on('console', (m) => {
    const t = m.text();
    if (keep.test(t)) console.log(t.length > 900 ? t.slice(0, 900) + '…' : t);
  });
  await page.goto('/runtime/web/botw.html?' +
    (process.env.NX_Q || 'limit=220000&exp=1&pace=1'));
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 1_100_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  const live = await page.evaluate(() => window.__nxShaders).catch(() => null);
  const nvn = await page.evaluate(() => window.__nxNvn).catch(() => null);
  fs.writeFileSync('/tmp/pwsk.log', (r.logs || []).join('\n'));
  if (nvn) fs.writeFileSync('/tmp/nvn-frame.json', JSON.stringify(nvn, null, 1));
  console.log('status', r.status, 'frames', r.frames, 'error', r.error);
  if (nvn) {
    console.log('nvt calls', nvn.calls, 'binds', JSON.stringify(nvn.binds));
    console.log('nvt hist', JSON.stringify(nvn.hist));
    if (nvn.callsList) {
      console.log('nvt seq', nvn.callsList.slice(0, 120).map(c => c.n).join(' '));
      fs.writeFileSync('/tmp/nvn-calls.json', JSON.stringify(nvn.callsList));
    }
    console.log('nvt draws', JSON.stringify(nvn.draws));
  }
  const sh = r.shaders || live || null;
  if (sh && sh.raw) {
    fs.writeFileSync('/tmp/shader-raw.json', JSON.stringify(sh.raw));
    console.log('raw headers', JSON.stringify(sh.raw.map(({ near, bytes, ...h }) => h)));
  }
  console.log('shaders(final)', JSON.stringify(sh && Object.fromEntries(
    Object.entries(sh).filter(([k]) => k !== 'raw' && k !== 'records' && k !== 'draws'))));
  if (sh && sh.draws) {
    fs.writeFileSync('/tmp/draws.json', JSON.stringify(sh.draws, null, 1));
    console.log('draw layout', JSON.stringify(sh.draws.layout),
                'stats', JSON.stringify(sh.draws.stats));
    for (const d of (sh.draws.samples || []).slice(0, 10))
      console.log('draw', d.tag, JSON.stringify(d).slice(0, 1200));
  }
  if (sh && sh.replay) {
    fs.writeFileSync('/tmp/replay.json', JSON.stringify(sh.replay, null, 1));
    console.log('replay', JSON.stringify(sh.replay));
  }
  await page.locator('#screen').screenshot({ path: '/tmp/nvn-replay.png' }).catch((e) => {
    console.log('screenshot failed', String(e).slice(0, 200));
  });
  if (sh) console.log('pipelines', sh.pipelines, 'failed', sh.pipelineFailed,
                       JSON.stringify(sh.pipelineErrors || []).slice(0, 600));
  if (sh && sh.records) {
    fs.writeFileSync('/tmp/shader-records.json', JSON.stringify(sh.records));
    const hits = sh.records.filter((r) => r.hit), miss = sh.records.filter((r) => !r.hit);
    const uniq = (a, f) => [...new Set(a.map(f))];
    console.log('records', sh.records.length, 'hit', hits.length, 'miss', miss.length);
    console.log('hit codes', JSON.stringify(uniq(hits, (r) => '0x' + (r.code >>> 0).toString(16)).slice(0, 24)));
    console.log('miss codes', JSON.stringify(uniq(miss, (r) => '0x' + (r.code >>> 0).toString(16)).slice(0, 24)));
    console.log('miss ctrl sample', JSON.stringify(uniq(miss, (r) => '0x' + (r.control >>> 0).toString(16)).slice(0, 12)));
    fs.writeFileSync('/tmp/hit-pairs.json', JSON.stringify(
      uniq(hits.map((r) => r.control + ':' + r.code), (x) => x)));
    fs.writeFileSync('/tmp/miss-pairs.json', JSON.stringify(
      uniq(miss.map((r) => r.control + ':' + r.code), (x) => x)));
  }

  /* TEMP DEBUG: where does the inventory shader code live in guest memory? */
  try {
    if (!process.env.NX_NEEDLE) throw new Error('skipped');
    const nd = JSON.parse(fs.readFileSync('/tmp/needle.json', 'utf8'));
    const code = nd.code_hex, ctrl = nd.ctrl_hex;
    const probes = [
      ['code-full', code],
      ['code@30', code.slice(0x30 * 2, 0x30 * 2 + 128)],
      ['code-head', code.slice(0, 128)],
      ['ctrl-full', ctrl],
      ['ctrl-head', ctrl.slice(0, 128)],
    ];
    const found = {};
    for (const [name, hex] of probes) {
      const r = await page.evaluate(([h, m]) => window.__nxFind(h, m), [hex, 8]);
      found[name] = r;
      console.log('find', name, JSON.stringify(r && { base: r.base, size: r.size, hits: r.hits, err: r.error }));
    }
    /* Dump around the code hit and any control hit. */
    const dumps = [];
    const codeHit = found['code-full'] && found['code-full'].hits && found['code-full'].hits[0];
    if (codeHit !== undefined) {
      const off = Math.max(0, codeHit - 0x2000);
      dumps.push({ tag: 'code', off, r: await page.evaluate(([o, n]) => window.__nxDump(o, n), [off, 0x5000]) });
    }
    const ctrlHit = found['ctrl-full'] && found['ctrl-full'].hits && found['ctrl-full'].hits[0];
    if (ctrlHit !== undefined) {
      const off = Math.max(0, ctrlHit - 0x1000);
      dumps.push({ tag: 'ctrl', off, r: await page.evaluate(([o, n]) => window.__nxDump(o, n), [off, 0x4000]) });
    }
    fs.writeFileSync('/tmp/dumps.json', JSON.stringify(dumps));
    console.log('dumps', dumps.map(d => d.tag + '@' + d.off + ' len=' + (d.r && d.r.len)).join(' '));
  } catch (e) {
    console.log('find failed', String(e));
  }
});
