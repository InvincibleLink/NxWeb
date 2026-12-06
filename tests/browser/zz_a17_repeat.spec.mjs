import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17/C3): determinism check — repeat 300 s exp=23 on the same
// build to separate scheduling variance from a build-level difference.
// Diagnostic only, not an official gate. Delete before any commit.
test('A17 exp23 300s repeat', async ({ page }) => {
  test.setTimeout(420_000);
  await page.goto('/runtime/web/botw.html?limit=300000&exp=23');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 390_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  const replay = (r.shaders || {}).replay || {};
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-exp23-300-repeat-d6.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-exp23-300-repeat-d6.log',
    (r.logs || []).join('\n') + '\n=== REPLAY ===\n' + JSON.stringify(replay) + '\n');
  console.log('replay', JSON.stringify(replay));
});
