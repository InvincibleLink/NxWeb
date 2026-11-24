import { test, expect } from '@playwright/test';

test('R3: BOTW sdk module enters nn::init::Start in wasm', async ({ page }) => {
  test.setTimeout(120_000);
  page.on('console', (m) => console.log('PAGE', m.type(), m.text()));
  page.on('pageerror', (e) => console.log('PAGEERROR', String(e)));
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__nxm && window.__nxm.nnMain === true, null, { timeout: 100_000 });
  const r = await page.evaluate(() => window.__botw || {});
  const logs = await page.evaluate(() => (window.__nxLogs || []).join('\n'));
  console.log('logs:\n' + logs.split('\n').slice(-60).join('\n'));
  console.log('botw:', JSON.stringify({ rc: r.rc, status: r.status, pc: String(r.pc), error: r.error }));
  expect(logs).toContain('[boot] entering');
  expect(logs).toContain('[loader] entry');
  // R3 milestone: sdk executes, SVCs dispatch, and the SDK reaches the service
  // manager connection. The guest Break is the next blocker (real sm IPC / HLE).
  expect(logs).toContain('ConnectToNamedPort');
  expect(logs).toContain('sm: Initialize');
  expect(logs).toContain('[boot] nnMain reached');
});
