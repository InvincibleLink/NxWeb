// SHA-256 (FIPS 180-4), enough for the NVN shader key: the key is
// sha256(control[:key_len] || code[:code_len]), computed while the guest's
// buffers are still mapped at nvnProgramSetShaders.
#ifndef NX_SHA256_H
#define NX_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint32_t h[8];
  uint64_t bits;      /* message length in bits */
  uint8_t buf[64];
  size_t fill;
} nx_sha256_ctx;

void nx_sha256_init(nx_sha256_ctx *c);
void nx_sha256_update(nx_sha256_ctx *c, const void *data, size_t len);
void nx_sha256_final(nx_sha256_ctx *c, uint8_t out[32]);

#endif
