// Compact NVNtextureView encoding used by the MIT NX2Apple reference runtime
// (dm/gfx/nvn/nvn_obj.h view_t). Opaque guest views are copyable 16-byte values.
#pragma once
#include <stdint.h>
#include <string.h>

static inline void nx_nvn_view_u16(uint8_t *v, unsigned off, uint16_t n) {
  memcpy(v + off, &n, sizeof n);
}
static inline uint16_t nx_nvn_view_read16(const uint8_t *v, unsigned off) {
  uint16_t n; memcpy(&n, v + off, sizeof n); return n;
}
static inline void nx_nvn_view_levels(uint8_t *v, unsigned base, unsigned count) {
  v[0] |= 1; v[2] = (uint8_t)base; v[3] = (uint8_t)count;
}
static inline void nx_nvn_view_layers(uint8_t *v, unsigned base, unsigned count) {
  v[0] |= 2; nx_nvn_view_u16(v, 6, (uint16_t)base); nx_nvn_view_u16(v, 8, (uint16_t)count);
}
static inline void nx_nvn_view_words(const uint8_t *v, uint32_t *w) {
  w[15] = w[16] = w[17] = w[18] = 0;
  w[19] = w[20] = w[21] = UINT32_MAX;
  if (!v) return;
  if (v[0] & 1) { w[15] = v[2]; w[16] = v[3]; }
  if (v[0] & 2) { w[17] = nx_nvn_view_read16(v, 6); w[18] = nx_nvn_view_read16(v, 8); }
  if (v[0] & 4) w[19] = nx_nvn_view_read16(v, 4);
  if (v[0] & 8) w[20] = v[1];
  if (v[0] & 16) w[21] = v[10] | (uint32_t)v[11] << 4 | (uint32_t)v[12] << 8 | (uint32_t)v[13] << 12;
}
static inline int nx_nvn_view_equal(const uint8_t *a, const uint8_t *b) {
  uint32_t wa[24] = {0}, wb[24] = {0};
  nx_nvn_view_words(a, wa); nx_nvn_view_words(b, wb);
  return a[0] == b[0] && memcmp(wa + 15, wb + 15, 7 * sizeof(uint32_t)) == 0;
}
