import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17): gate watcher run — find who writes scene-switch gate
// 0x3c9fd98 (read by 0x1e10470). Diagnostic only, not an official gate.
test('A17 gate watcher 300s exp23', async ({ page }) => {
  test.setTimeout(420_000);
  await page.goto('/runtime/web/botw.html?limit=300000&exp=23');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 390_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-gate-watcher-300-d6.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-gate-watcher-300-d6.log', (r.logs || []).join('\n') + '\n');
  console.log('done');
});
