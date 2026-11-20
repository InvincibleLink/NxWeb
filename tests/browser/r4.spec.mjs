import { test, expect } from '@playwright/test';

// R4 milestone: the SDK boot completes service/HID/display bring-up, resolves the
// NVN interface through the host bootstrap, and runs the guest thread manager.
// The run is allowed to still be executing when the harness reports: this spec
// asserts the reached milestones, not the absence of a next blocker.
test('R4: BOTW reaches NVN init and runs guest threads', async ({ page }) => {
  test.setTimeout(120_000);
  page.on('console', (m) => console.log('PAGE', m.type(), m.text()));
  page.on('pageerror', (e) => console.log('PAGEERROR', String(e)));
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 110_000 });
  const r = await page.evaluate(() => window.__botw);
  const logs = (r.logs || []).join('\n');
  console.log('botw:', JSON.stringify({ rc: r.rc, status: r.status, running: r.running, error: r.error }));

  expect(logs).toContain('[boot] nnMain reached');
  // The service manager, display and input bring-up are host HLE now.
  expect(logs).toContain('sm: Initialize');
  // NVN is taken over: the sdk driver never runs, the game resolves its procs.
  expect(logs).toContain('[nvn] proc nvnDeviceInitialize');
  expect(logs).toContain('[nvn] proc nvnDeviceGetProcAddress');
  expect(logs).toContain('[nvn] proc nvnWindowInitialize');
  expect(logs).toContain('[nvn] proc nvnQueueInitialize');
  // Guest threads are created, given alias stacks and TLS.
  expect(logs).toContain('[gt] pthread_create');
  expect(logs).toContain('MapMemory dst=');
  // No lifter holes: a case label or indirect target must never be missing.
  expect(logs).not.toContain('unlifted target');
});
