// R1 test worker: proves the synchronous RomFS read bridge.
// It loads the RomFS index, picks known system files and reads them with
// Atomics.wait while a sibling worker performs HTTP Range requests.
const ROMFS_URL = '/data/botw160/romfs/romfs.bin';
const INDEX_URL = '/data/botw160/romfs/index.json';
const MAX_READ = 1 << 20;

const controlSab = new SharedArrayBuffer(16 + MAX_READ);
const control = new Int32Array(controlSab, 0, 4);
const data = new Uint8Array(controlSab, 16);
const fsWorker = new Worker('/runtime/web/fs-worker.js');

// Creating a nested worker does not guarantee that its code is running.
// Await its handshake while the parent can still process startup messages.
// Starting Atomics.wait earlier can prevent the child from becoming ready.
const fsReady = new Promise((resolve, reject) => {
  const timer = setTimeout(() => reject(new Error('RomFS worker readiness timed out')), 30_000);
  fsWorker.addEventListener('message', (event) => {
    if (event.data?.type === 'ready') { clearTimeout(timer); resolve(); }
  });
  // A failed child must reject startup, rather than strand the blocking reader.
  fsWorker.addEventListener('error', (event) => {
    clearTimeout(timer); reject(new Error(event.message || 'RomFS worker startup failed'));
  }, { once: true });
});

function readBlocking(offset, size) {
  if (size > MAX_READ) throw new Error(`read ${size} exceeds bridge buffer`);
  Atomics.store(control, 0, 0);
  Atomics.store(control, 1, 0);
  Atomics.store(control, 2, 0);
  fsWorker.postMessage({ url: ROMFS_URL, offset, size, ctl: controlSab });
  const r = Atomics.wait(control, 0, 0, 30_000);
  if (r === 'timed-out') throw new Error('RomFS read timed out');
  if (Atomics.load(control, 0) !== 1) throw new Error('RomFS read failed');
  const n = Atomics.load(control, 2);
  return data.slice(0, n);
}

async function sha256(bytes) {
  const d = await crypto.subtle.digest('SHA-256', bytes);
  return [...new Uint8Array(d)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

async function main() {
  // Yield until the child is able to service the first synchronous read.
  await fsReady;
  const index = await (await fetch(INDEX_URL)).json();
  const byPath = new Map(index.files.map((f) => [f.path, f]));
  const targets = ['System/Version.txt', 'System/RegionLangMask.txt', 'System/font/nvn_font/nvn_font.ntx'];
  const out = [];
  for (const path of targets) {
    const f = byPath.get(path);
    if (!f) throw new Error(`index has no ${path}`);
    const bytes = readBlocking(f.offset, f.size);
    out.push({ path, offset: f.offset, size: f.size, sha256: await sha256(bytes), head: Array.from(bytes.slice(0, 16)) });
  }
  return { ok: true, indexFiles: index.files.length, romfsSize: index.romfs_size, reads: out };
}

main().then(
  (r) => { self.postMessage(r); },
  (e) => { self.postMessage({ ok: false, error: String(e.stack || e) }); },
);
