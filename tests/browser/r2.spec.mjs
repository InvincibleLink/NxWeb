import { test, expect } from '@playwright/test';

test('R2: lifted AArch64 fixture runs in wasm', async ({ page }) => {
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto('/runtime/web/test-guest.html');
  await page.waitForFunction(() => window.__guestDone === true, null, { timeout: 60_000 });
  const r = await page.evaluate(() => window.__guest);
  console.log('guest wasm:', JSON.stringify(r, null, 2));
  expect(r.error || '').toBe('');
  expect(r.fails).toBe(0);
  expect(r.json.cases.length).toBeGreaterThanOrEqual(6);
  expect(r.json.cases.every((c) => c.ok)).toBe(true);
  expect(errors).toEqual([]);
});
