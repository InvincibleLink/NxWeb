import { test, expect } from '@playwright/test';

test('WebGPU adapter, device and triangle readback in Chrome', async ({ page }) => {
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto('/runtime/web/index.html');
  await page.waitForFunction(() => window.__nxwebDone === true, null, { timeout: 120_000 });
  const r = await page.evaluate(() => window.__nxweb);
  console.log('spikeB:', JSON.stringify(r.spikeB, null, 2));
  console.log('page errors:', errors);
  expect(r.spikeB, 'spike B present').toBeTruthy();
  expect(r.spikeB.ok, `WebGPU: ${r.spikeB.error || ''}`).toBe(true);
  expect(r.spikeB.non_clear_pixels).toBeGreaterThan(1000);
  await page.screenshot({ path: 'tests/browser/screenshots/r0-gpu.png', fullPage: true });
});
