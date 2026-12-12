import { test, expect } from '@playwright/test';
import fs from 'node:fs';
import crypto from 'node:crypto';

const ROOT = process.cwd();
const ROMFS = `${ROOT}/data/botw160/romfs/romfs.bin`;
const INDEX = `${ROOT}/data/botw160/romfs/index.json`;
const TARGETS = ['System/Version.txt', 'System/RegionLangMask.txt', 'System/font/nvn_font/nvn_font.ntx'];

test('R1: RomFS index + synchronous HTTP Range bridge', async ({ page }) => {
  test.skip(!fs.existsSync(ROMFS) || !fs.existsSync(INDEX), 'BOTW artifacts not imported (run tools/import_botw.py)');

  const index = JSON.parse(fs.readFileSync(INDEX, 'utf8'));
  const byPath = new Map(index.files.map((f) => [f.path, f]));
  const fd = fs.openSync(ROMFS, 'r');
  const expected = {};
  for (const p of TARGETS) {
    const f = byPath.get(p);
    const buf = Buffer.alloc(f.size);
    fs.readSync(fd, buf, 0, f.size, f.offset);
    expected[p] = { size: f.size, sha256: crypto.createHash('sha256').update(buf).digest('hex') };
  }
  fs.closeSync(fd);

  // Delay nested-worker startup while the index endpoint remains fast.
  // The parent must yield for readiness, rather than block child startup.
  // This checks the actual Range bridge and all three existing file hashes.
  await page.route('**/runtime/web/fs-worker.js', async (route) => {
    await new Promise((resolve) => setTimeout(resolve, 250));
    await route.continue();
  });
  await page.goto('/runtime/web/test-romfs.html');
  await page.waitForFunction(() => window.__romfsDone === true, null, { timeout: 60_000 });
  const r = await page.evaluate(() => window.__romfs);
  console.log('romfs bridge:', JSON.stringify(r, null, 2));

  expect(r.ok, r.error || '').toBe(true);
  expect(r.indexFiles).toBe(index.files.length);
  expect(r.romfsSize).toBe(index.romfs_size);
  for (const p of TARGETS) {
    const got = r.reads.find((x) => x.path === p);
    expect(got, p).toBeTruthy();
    expect(got.size).toBe(expected[p].size);
    expect(got.sha256, `${p} sha256`).toBe(expected[p].sha256);
  }
});
