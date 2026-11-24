import { test } from '@playwright/test';
import fs from 'fs';
test('dump logs', async ({ page }) => {
  test.setTimeout(200_000);
  page.on('console', (m) => console.log('[console]', m.type(), m.text()));
  page.on('pageerror', (e) => console.log('[pageerror]', e && e.stack || e));
  page.on('worker', (w) => {
    console.log('[worker] created', w.url());
    w.on('console', (m) => console.log('[wconsole]', m.type(), m.text()));
    w.on('close', () => console.log('[worker] closed'));
  });
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 190_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  fs.writeFileSync('/tmp/botw.log', (r.logs || []).join('\n'));
  console.log('status', r.status, 'frames', r.frames, 'waits', r.waits, 'keys', Object.keys(r));
  console.log('error', r.error);
});
