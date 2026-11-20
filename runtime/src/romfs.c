// RomFS access: compact index (preloaded) + synchronous HTTP Range reads.
#include "cpu.h"
#include "romfs.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

static uint8_t *g_index;
static uint32_t g_count, g_entries, g_strings, g_strings_size;
static int g_ready;

#ifdef __EMSCRIPTEN__
// Runs in a Web Worker: synchronous XHR is allowed there and blocks the guest
// thread exactly like a file read. 64-bit offset split into two 32-bit halves.
EM_JS(int, nx_range_fetch, (const char *url, uint32_t lo, uint32_t hi, uint32_t size, uint32_t dst), {
  try {
    const off = hi * 4294967296 + lo;
    const xhr = new XMLHttpRequest();
    xhr.open('GET', UTF8ToString(url), false);
    xhr.setRequestHeader('Range', 'bytes=' + off + '-' + (off + size - 1));
    xhr.responseType = 'arraybuffer';
    xhr.send(null);
    if (xhr.status !== 206 && xhr.status !== 200) return -1;
    const bytes = new Uint8Array(xhr.response);
    if (bytes.length > size) return -1;
    HEAPU8.set(bytes, dst);
    return bytes.length;
  } catch (e) { return -2; }
});
#else
static int nx_range_fetch(const char *url, uint32_t lo, uint32_t hi, uint32_t size, uint32_t dst) {
  (void)url; (void)lo; (void)hi; (void)size; (void)dst; return -2;
}
#endif

int nx_romfs_init(const char *index_path) {
  FILE *f = fopen(index_path, "rb");
  if (!f) return -1;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  if (n < 24) { fclose(f); return -2; }
  g_index = malloc((size_t)n);
  if (!g_index) { fclose(f); return -3; }
  if (fread(g_index, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(g_index); g_index = NULL; return -4; }
  fclose(f);
  if (memcmp(g_index, "NXROMFS1", 8)) { free(g_index); g_index = NULL; return -5; }
  uint32_t ver;
  memcpy(&ver, g_index + 8, 4);
  memcpy(&g_count, g_index + 12, 4);
  memcpy(&g_entries, g_index + 16, 4);
  memcpy(&g_strings, g_index + 20, 4);
  g_strings_size = (uint32_t)n - g_strings;
  g_ready = 1;
  fprintf(stderr, "[romfs] index: %u files, %u bytes\n", g_count, (unsigned)n);
  return 0;
}

int nx_romfs_lookup(const char *path, uint64_t *off, uint64_t *size) {
  if (!g_ready) return -1;
  // The index is sorted by path bytes; binary search.
  uint32_t lo = 0, hi = g_count;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2;
    const uint8_t *e = g_index + g_entries + (size_t)mid * 24;
    uint32_t noff, nlen;
    memcpy(&noff, e + 16, 4);
    memcpy(&nlen, e + 20, 4);
    const char *p = (const char *)(g_index + g_strings + noff);
    int c = strncmp(path, p, nlen);
    if (c == 0 && path[nlen] != 0) c = 1;
    if (c == 0) {
      if (off) memcpy(off, e, 8);
      if (size) memcpy(size, e + 8, 8);
      return 0;
    }
    if (c < 0) hi = mid; else lo = mid + 1;
  }
  return -2;
}

int nx_romfs_read(uint64_t offset, void *dst, size_t size) {
  if (!g_ready || size > 0x7fffffff) return -1;
  return nx_range_fetch("/data/botw160/romfs/romfs.bin",
                        (uint32_t)offset, (uint32_t)(offset >> 32),
                        (uint32_t)size, (uint32_t)(uintptr_t)dst);
}
