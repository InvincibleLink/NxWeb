import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG (A17): does host replay load perturb the guest's stage-11
// completion? Same build/exp, draw replay disabled. Diagnostic only.
test('A17 exp23 300s replay off', async ({ page }) => {
  test.setTimeout(420_000);
  await page.goto('/runtime/web/botw.html?limit=300000&exp=23&replay=off');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 390_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  await page.locator('#screen').screenshot({ path: '/tmp/nxweb-exp23-300-replayoff-d6.png' }).catch(() => {});
  fs.writeFileSync('/tmp/a17-exp23-300-replayoff-d6.log', (r.logs || []).join('\n') + '\n');
  console.log('done');
});
