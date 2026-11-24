import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG spec: full browser-side (Tint) sweep of the offline WGSL cache.
test('wgsl cache full sweep', async ({ page }) => {
  test.setTimeout(3_600_000);
  page.on('console', (m) => { if (m.type() === 'error') console.log('[console]', m.text()); });
  await page.goto('/tests/browser/wgsl-check.html?mode=spread&n=100000');
  await page.waitForFunction(() => window.__wgslCheck && window.__wgslCheck.done === true,
                             null, { timeout: 3_500_000 });
  const r = await page.evaluate(() => window.__wgslCheck);
  console.log('full sweep picked', r.picked, 'ok', r.ok, 'failed', r.failed.length,
              'warnings', r.warnings);
  fs.writeFileSync('/tmp/tint-all.json',
    JSON.stringify(Object.fromEntries(r.failed.map((f) => [f.key, [f.why]])), null, 1));
  const kinds = {};
  for (const f of r.failed)
    for (const k of [f.why.split(':').slice(1).join(':').trim().slice(0, 70)])
      kinds[k] = (kinds[k] || 0) + 1;
  for (const [k, n] of Object.entries(kinds).sort((a, b) => b[1] - a[1]).slice(0, 15))
    console.log(n, k);
});
