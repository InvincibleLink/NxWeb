import { test } from '@playwright/test';

test('rdr trace', async ({ page }) => {
  test.setTimeout(200_000);
  page.on('console', (m) => {
    const t = m.text();
    if (/\[(audrenchk|audren|tmp|frame|sync|evw|tw0|tw2?|tw|disp|pres|wd|boot|gt|fault|rdr|fac|att|slot|impl|any|anyin|rq|fcin|gl|sm|smx|rst|gate|own|mgr|fname|gl2|w|ctor|gl3|gl4|anychk|cl4|cl8|clsw|key|node|res|fin|setn|setn2|mcpy|pl|fl|hw|iw|auto|inst|fx|fl7|tail|unitinit|unitlookup|lay|lw|anyn|sz|nx|fact|nw|np|tick|brk|svc|ipc|guest)\]|phase:|ABORT|Aborted|ERROR|crash/i.test(t)) console.log(t);
  });
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 190_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  const all = r.logs || [];
  console.log('--- tail of', all.length, 'log lines ---');
  for (const l of all.slice(-120)) console.log('TAIL', l);
  console.log('status', r.status, 'rc', r.rc, 'running', r.running, 'error', r.error);
});
