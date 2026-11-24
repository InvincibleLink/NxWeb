import { test } from '@playwright/test';

// C1 evidence: capture the worker-owned WebGPU canvas at several boot stages.
test('canvas screenshots', async ({ page }) => {
  test.setTimeout(200_000);
  page.on('console', (m) => {
    const t = m.text();
    if (/webgpu|phase: instantiated|\[fl\]|\[sm\]/.test(t)) console.log(t);
  });
  await page.goto('/runtime/web/botw.html');
  const hud = async () => (await page.locator('#hud').textContent().catch(() => '')) || '';
  for (const [ms, name] of [[15000, 'a'], [30000, 'b'], [60000, 'c'], [120000, 'd']]) {
    await page.waitForTimeout(ms === 15000 ? 15000 : ms - (ms === 30000 ? 15000 : ms === 60000 ? 30000 : 60000));
    await page.locator('#screen').screenshot({ path: `/tmp/nxweb-canvas-${name}.png` });
    console.log(`shot ${name}: ` + await hud());
  }
});
