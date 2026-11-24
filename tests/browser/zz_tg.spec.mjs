import { test } from '@playwright/test';
import fs from 'fs';

// TEMP DEBUG spec: scene-manager update gate ([tg]) plus scene/sequence context.
test('transition gate probe', async ({ page }) => {
  test.setTimeout(600_000);
  const keep = /\[(tg|as|s4|tk|th|wv|af|scx|sm2|pe|gc|ce|sw|dl|tv|tp|tw|jt|tb|st8|arb|le|rw|ld|is|tls|sq|aj|jb|lk|pl|dt|k0|k1|k2|kf|m0|gt|nx|wk|stk|own|sync|tc|rl|nvnfps|tbr)\]|unlifted|phase:|ABORT|Aborted|guest memory fault/;
  page.on('console', (m) => {
    const t = m.text();
    if (keep.test(t)) console.log(t.length > 900 ? t.slice(0, 900) + '…' : t);
  });
  await page.goto('/runtime/web/botw.html?limit=300000');
  await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 580_000 }).catch(() => {});
  const r = await page.evaluate(() => window.__botw).catch(() => ({}));
  fs.writeFileSync('/tmp/pwtg.log', (r.logs || []).join('\n'));
  console.log('status', r.status, 'frames', r.frames, 'waits', r.waits, 'error', r.error);
});
