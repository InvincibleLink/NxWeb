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
  // The guest keeps running (game frame loop), so wait for the milestone
  // itself instead of the worker's 150 s timeout.  Accept either the page-side
  // marker (when the worker forwards it) or the worker's completion flag.
  await page.waitForFunction(() => (window.__nxm && window.__nxm.devInt1 === true &&
                                   window.__nxm.pthread === true && window.__nxm.mapMemory === true) ||
                                   window.__botwDone === true, null, { timeout: 100_000 });
  const r = await page.evaluate(() => window.__botw || {});
  const pageLogs = await page.evaluate(() => (window.__nxLogs || []).join('\n'));
  /* The worker's log array carries the C-side stderr lines (the [nvn] proc
     markers); the page-side array only sees forwarded messages.  Test both. */
  const logs = ((r.logs || []).join('\n')) + '\n' + pageLogs;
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
  // NVN device creation reports the two feature-level integers BOTW checks
  // before it initialises the graphics system and the slot arena.
  expect(logs).toContain('[nvn] DeviceGetInteger pname=0');
  expect(logs).toContain('-> 0x35');
  expect(logs).toContain('DeviceGetInteger pname=1');
  expect(logs).toContain('-> 0x137');
  // A fault through a loaded pointer is only acceptable at the documented
  // resource-archive blocker; any other unlifted target is a lifter hole.
  for (const line of logs.split('\n').filter((l) => l.includes('unlifted target')))
    expect(line).toContain('addr=0xbeef2929beef2929');
});
