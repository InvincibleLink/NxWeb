// Runs the wasm game in a Web Worker so synchronous Range reads (XHR) and
// Atomics.wait are legal, and the page stays responsive.
let logs = [];
function post(type, extra) { postMessage({ type, ...extra }); }
function push(s) { const t = String(s); logs.push(t); if (logs.length > 4000) logs.shift(); post('log', { s: t }); }

try {
  const { default: createNxBotw } = await import('/build/wasm/botw_main.js');
  const m = await createNxBotw({
    locateFile: (p) => '/build/wasm/' + p,
    print: push,
    printErr: push,
    onAbort: (w) => push('ABORT: ' + w),
  });
  push('phase: instantiated');
  const rc = m._nx_boot_default();
  post('done', { rc, status: m.UTF8ToString(m._nx_status()), logs });
} catch (e) {
  post('done', { error: String(e && e.stack || e), logs });
}
