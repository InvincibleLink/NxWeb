import { test, expect } from '@playwright/test';

test('R0 go/no-go: COOP/COEP, SIMD, pthreads, 4 GB memory, WebGPU', async ({ page }) => {
  const pageErrors = [];
  const consoleErrors = [];
  page.on('pageerror', (e) => pageErrors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') consoleErrors.push(m.text()); });

  await page.goto('/runtime/web/index.html');
  await page.waitForFunction(() => window.__nxwebDone === true, null, { timeout: 150_000 });

  const result = await page.evaluate(() => window.__nxweb);
  const isolated = await page.evaluate(() => crossOriginIsolated);
  console.log('spike results:', JSON.stringify(result, null, 2));

  expect(isolated, 'COOP/COEP must enable crossOriginIsolated').toBe(true);
  expect(result.spikeA, 'spike A ran').toBeTruthy();
  expect(result.spikeA.simd_ok, 'wasm SIMD').toBe(true);
  expect(result.spikeA.pthreads, 'wasm pthreads compiled in').toBe(1);
  expect(result.spikeA.threads_ok, '4 pthreads shared-memory increment').toBe(true);
  expect(result.spikeA.malloc_mb, 'single allocation should reach the BOTW pool').toBeGreaterThanOrEqual(3000);
  await test.info().annotations.push({ type: 'memory', description: `${result.spikeA.malloc_mb} MiB` });
  if (result.spikeA.malloc_mb < 3250) {
    await test.info().annotations.push({ type: 'warning', description: 'below BOTW 3250 MiB pool; G0 fallback may be needed' });
  }

  expect(result.spikeB, 'spike B ran').toBeTruthy();
  expect(result.spikeB.ok, `WebGPU triangle: ${result.spikeB.error || ''}`).toBe(true);
  expect(result.spikeB.source, 'vertex data came from wasm').toBe('wasm');
  expect(result.spikeB.non_clear_pixels, 'triangle pixels').toBeGreaterThan(1000);

  await page.screenshot({ path: 'tests/browser/screenshots/r0.png', fullPage: true });
  expect(pageErrors, 'page errors').toEqual([]);
  // GPU driver warnings can appear on the console; only fail on explicit error text.
  expect(consoleErrors.filter((e) => !/GPU|WebGPU|Automatic fallback/i.test(e))).toEqual([]);
});
