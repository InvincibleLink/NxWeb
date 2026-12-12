// FS worker: serves synchronous guest reads over HTTP Range.
// The game worker blocks in Atomics.wait while this worker fetches.
self.onmessage = async (e) => {
  const { url, offset, size, ctl } = e.data || {};
  const control = new Int32Array(ctl, 0, 4);
  const data = new Uint8Array(ctl, 16);
  try {
    const end = offset + size - 1;
    const res = await fetch(url, { headers: { Range: `bytes=${offset}-${end}` } });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    const bytes = new Uint8Array(await res.arrayBuffer());
    if (bytes.length !== size) throw new Error(`short read ${bytes.length}/${size}`);
    data.set(bytes);
    Atomics.store(control, 2, size);
    Atomics.store(control, 1, 0);
    Atomics.store(control, 0, 1);
    Atomics.notify(control, 0);
  } catch (err) {
    Atomics.store(control, 1, 1);
    Atomics.store(control, 0, -1);
    Atomics.notify(control, 0);
    self.postMessage({ error: String(err) });
  }
};

// Nested workers may need their parent's event loop to finish startup.
// Signal readiness only after the request handler is installed.
// The parent must await this before entering its blocking Atomics.wait.
self.postMessage({ type: 'ready' });
