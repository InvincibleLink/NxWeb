import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17/C3): does stage 11 -> 12 complete beyond 300 s on the same
// build? Diagnostic only, not an official gate. Delete before any commit.
test('A17 exp23 600s long run', async ({ page }) => {
  test.setTimeout(780_000);
  await page.goto('/runtime/web/botw.html?limit=600000&exp=23');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 740_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  const dumps = await page.evaluate(() => window.__nxShaderDump || []).catch(() => []);
  const replay = (r.shaders || {}).replay || {};
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-exp23-600-d6.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-exp23-600-d6.log',
    (r.logs || []).join('\n') + '\n=== REPLAY ===\n' + JSON.stringify(replay) + '\n');
  fs.writeFileSync('/tmp/a17-shaderdumps-exp23-600-d6.json', JSON.stringify(dumps));
  console.log('dumps', dumps.length, 'replay', JSON.stringify(replay));
});
