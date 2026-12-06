import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17): identify whether load-task d8+0x40 completion (2 -> 6)
// is performed by an aligned exclusive CAS. Diagnostic only, not a gate.
test('A17 exclusive-store watcher 300s exp23', async ({ page }) => {
  test.setTimeout(420_000);
  await page.goto('/runtime/web/botw.html?limit=300000&exp=23');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 390_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-a17-d8x-300.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-d8x-300.log', (r.logs || []).join('\n') + '\n');
  console.log('done');
});
