// TEMP DEBUG: report uncaught errors from Emscripten pthread workers.  A trap or
// abort inside a nested worker otherwise only surfaces as "Pthread ... sent an
// error! undefined:undefined: undefined" with the original stack lost.
(function () {
  if (typeof importScripts !== 'function') return;  // only inside workers
  function report(kind, e) {
    var msg = '';
    try {
      if (e && e.error && (e.error.stack || e.error.message)) msg = e.error.stack || e.error.message;
      else if (e && e.message) msg = e.message;
      else if (e && e.reason) msg = e.reason.stack || String(e.reason);
      else msg = String(e);
    } catch (_) { msg = '<unprintable>'; }
    try {
      var where = (e && e.filename ? e.filename : '?') + ':' +
                  (e && e.lineno ? e.lineno : '?') + ':' +
                  (e && e.colno ? e.colno : '?');
      self.postMessage({ cmd: 'onAbort', arg: '[diag] ' + kind + ' ' + msg + ' @' + where });
    } catch (_) {}
  }
  self.addEventListener('error', function (e) { report('error', e); });
  self.addEventListener('unhandledrejection', function (e) { report('rejection', e); });
})();
