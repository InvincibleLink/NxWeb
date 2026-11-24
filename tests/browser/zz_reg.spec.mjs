import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG spec: scene-request consumption ([rq]/[rg]/[th]/[cs]).
test('registry probe', async ({ page }) => {
  test.setTimeout(220_000);
  const keep = /\[(rq|rg|th|cs|gc|wv|sw|dl|df|ap|sm|scx)\]|phase:|ABORT|Aborted/;
  page.on('console', (m) => {
    const t = m.text();
    if (keep.test(t)) console.log(t.length > 900 ? t.slice(0, 900) + '…' : t);
  });
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 200_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  fs.writeFileSync('/tmp/pwreg.log', (r.logs || []).join('\n'));
  console.log('status', r.status, 'frames', r.frames, 'waits', r.waits, 'error', r.error);
});
