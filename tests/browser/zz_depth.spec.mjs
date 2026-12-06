import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17): validate the exp=23 re-submission path and scene-switch
// gate sample for 300 s. Diagnostic only, not an official gate.
test('A17 exp23 300s validation', async ({ page }) => {
  test.setTimeout(420_000);
  await page.goto('/runtime/web/botw.html?limit=300000&exp=23');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 390_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  const dumps = await page.evaluate(() => window.__nxShaderDump || []).catch(() => []);
  const replay = (r.shaders || {}).replay || {};
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-exp23-300-20261128.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-exp23-300-20261128.log',
    (r.logs || []).join('\n') + '\n=== REPLAY ===\n' + JSON.stringify(replay) + '\n');
  fs.writeFileSync('/tmp/a17-shaderdumps-exp23-20261128.json', JSON.stringify(dumps));
  console.log('dumps', dumps.length, 'replay', JSON.stringify(replay));
});
