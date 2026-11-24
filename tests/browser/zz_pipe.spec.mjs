import { test } from '@playwright/test';
test('f32 literal range', async ({ page }) => {
  await page.goto('/tests/browser/wgsl-check.html?mode=pipe&n=40');
  await page.waitForFunction(() => window.__wgslCheck && window.__wgslCheck.done === true, null, { timeout: 120000 });
  const r = await page.evaluate(() => window.__wgslCheck);
  console.log('ok', r.ok, 'failed', r.failed.length);
  for (const f of r.failed) console.log('REJECT', f.key, f.why);
});
