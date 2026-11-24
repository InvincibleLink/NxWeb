import { test } from '@playwright/test';
import fs from 'fs';

// nxweb-2a bring-up trace: task/layout names plus synchronization state.
test('2a name trace', async ({ page }) => {
  test.setTimeout(200_000);
  const keep = /\[(ent|reg|oe|ly|sa|wa|arb|gt|tc|bt|res|sh|le|tn|setup|pc|jwo|wq|ww|own|cs|ring|xl|yz2)\]|phase:|ABORT|Aborted/;
  page.on('console', (m) => {
    const t = m.text();
    if (keep.test(t)) console.log(t.length > 600 ? t.slice(0, 600) + '…' : t);
  });
  await page.goto('/runtime/web/botw.html');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 190_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  fs.writeFileSync('/tmp/pw2a.log', (r.logs || []).join('\n'));
  console.log('status', r.status, 'frames', r.frames, 'waits', r.waits, 'error', r.error);
});
