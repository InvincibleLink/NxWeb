import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (bring-up): startup-flow state machine, job-manager and audren mix.
test('startup flow trace', async ({ page }) => {
  test.setTimeout(200_000);
  const keep = /\[(fl|lc|sc|sw|sm|st|gs|jm|oe|ap|apw|sq|nvnfps|nvnfs|nvnc2)\]|phase:|ABORT|Aborted|error/;
  page.on('console', (m) => {
    const t = m.text();
    if (keep.test(t)) console.log(t.length > 700 ? t.slice(0, 700) + '…' : t);
  });
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 190_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  fs.writeFileSync('/tmp/botw.log', (r.logs || []).join('\n'));
  console.log('status', r.status, 'frames', r.frames, 'waits', r.waits, 'error', r.error);
});
