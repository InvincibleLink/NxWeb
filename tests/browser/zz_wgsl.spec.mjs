import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG spec: browser-side (Tint) validation of the offline WGSL cache.
for (const [mode, n] of [['spread', 40], ['complex', 20], ['stage', 30]]) {
  test(`wgsl cache compiles in Chrome (${mode}, n=${n})`, async ({ page }) => {
    test.setTimeout(600_000);
    page.on('console', (m) => { if (m.type() === 'error') console.log('[console]', m.text()); });
    await page.goto(`/tests/browser/wgsl-check.html?mode=${mode}&n=${n}`);
    await page.waitForFunction(() => window.__wgslCheck && window.__wgslCheck.done === true,
                               null, { timeout: 580_000 });
    const r = await page.evaluate(() => window.__wgslCheck);
    console.log(mode, 'picked', r.picked, 'ok', r.ok, 'failed', r.failed.length,
                'warnings', r.warnings);
    fs.writeFileSync(`/tmp/tint-${mode}.json`,
      JSON.stringify(Object.fromEntries(r.failed.map((f) => [f.key, [f.why]])), null, 1));
    for (const f of r.failed.slice(0, 20)) console.log('  FAIL', f.key.slice(0, 16), f.stage, f.why);
  });
}
