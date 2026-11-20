// Runs the wasm game in a Web Worker so synchronous Range reads (XHR) and
// Atomics.wait are legal, and the page stays responsive. The guest boots on its
// own thread so this worker can report progress while it runs.
let logs = [];
function post(type, extra) { postMessage({ type, ...extra }); }
function push(s) { const t = String(s); logs.push(t); if (logs.length > 6000) logs.shift(); post('log', { s: t }); }

try {
  const { default: createNxBotw } = await import('/build/wasm/botw_main.js');
  const m = await createNxBotw({
    locateFile: (p) => '/build/wasm/' + p,
    print: push,
    printErr: push,
    onAbort: (w) => push('ABORT: ' + w),
  });
  push('phase: instantiated');
  m._nx_boot_async();
  const started = Date.now();
  const timer = setInterval(() => {
    const running = m._nx_boot_done_flag() === 0;
    const status = m.UTF8ToString(m._nx_status());
    if (running) push('phase: running ' + status + ' (' + Math.round((Date.now() - started) / 1000) + 's)');
    if (!running || Date.now() - started > 40000) {
      clearInterval(timer);
      post('done', { rc: 0, status, running, logs });
    }
  }, 2000);
} catch (e) {
  post('done', { error: String(e && e.stack || e), logs });
}
