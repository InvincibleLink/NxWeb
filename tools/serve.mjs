#!/usr/bin/env node
// NxWeb dev server: COOP/COEP (for SharedArrayBuffer) + HTTP Range (for RomFS).
import http from 'node:http';
import fs from 'node:fs';
import fsp from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = process.env.NXWEB_ROOT || path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const PORT = Number(process.env.PORT || 8080);
const HOST = process.env.HOST || '127.0.0.1';

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.wasm': 'application/wasm',
  '.wgsl': 'text/plain; charset=utf-8',
  '.bin': 'application/octet-stream',
  '.png': 'image/png',
  '.jpg': 'image/jpeg',
  '.ico': 'image/x-icon',
};

function headers(extra = {}) {
  return {
    'Cross-Origin-Opener-Policy': 'same-origin',
    'Cross-Origin-Embedder-Policy': 'require-corp',
    'Cross-Origin-Resource-Policy': 'same-origin',
    'Cache-Control': 'no-store',
    ...extra,
  };
}

function safePath(urlPath) {
  const decoded = decodeURIComponent(urlPath.split('?')[0]);
  const p = path.normalize(decoded).replace(/^(\.\.[/\\])+/, '');
  return path.join(ROOT, p);
}

function parseRange(value, size) {
  const m = /^bytes=(\d*)-(\d*)$/.exec(value || '');
  if (!m) return null;
  let start = m[1] === '' ? null : Number(m[1]);
  let end = m[2] === '' ? null : Number(m[2]);
  if (start === null && end === null) return null;
  if (start === null) { start = size - end; end = size - 1; }
  else if (end === null || end >= size) end = size - 1;
  if (start < 0 || start > end || start >= size) return { invalid: true };
  return { start, end };
}

const server = http.createServer(async (req, res) => {
  try {
    const url = new URL(req.url, `http://${req.headers.host}`);
    if (url.pathname === '/favicon.ico') {
      res.writeHead(204, headers()); return res.end();
    }
    if (url.pathname === '/health') {
      res.writeHead(200, headers({ 'Content-Type': 'text/plain' }));
      return res.end('ok');
    }
    let file = safePath(url.pathname);
    if (!file.startsWith(ROOT)) {
      res.writeHead(403, headers()); return res.end('forbidden');
    }
    let st;
    try { st = await fsp.stat(file); } catch { res.writeHead(404, headers()); return res.end('not found'); }
    if (st.isDirectory()) {
      file = path.join(file, 'index.html');
      try { st = await fsp.stat(file); } catch { res.writeHead(404, headers()); return res.end('not found'); }
    }
    const type = MIME[path.extname(file).toLowerCase()] || 'application/octet-stream';
    const base = { 'Content-Type': type, 'Accept-Ranges': 'bytes' };

    const range = parseRange(req.headers.range, st.size);
    if (range?.invalid) {
      res.writeHead(416, headers({ ...base, 'Content-Range': `bytes */${st.size}` }));
      return res.end();
    }
    if (range) {
      const len = range.end - range.start + 1;
      res.writeHead(206, headers({
        ...base,
        'Content-Range': `bytes ${range.start}-${range.end}/${st.size}`,
        'Content-Length': String(len),
      }));
      fs.createReadStream(file, { start: range.start, end: range.end }).pipe(res);
      return;
    }
    res.writeHead(200, headers({ ...base, 'Content-Length': String(st.size) }));
    if (req.method === 'HEAD') return res.end();
    fs.createReadStream(file).pipe(res);
  } catch (err) {
    console.error('[serve]', err);
    if (!res.headersSent) res.writeHead(500, headers());
    res.end('internal error');
  }
});

server.listen(PORT, HOST, () => {
  console.log(`NxWeb dev server: http://${HOST}:${PORT}`);
  console.log(`  root: ${ROOT}`);
  console.log(`  COOP/COEP + Range enabled`);
});
