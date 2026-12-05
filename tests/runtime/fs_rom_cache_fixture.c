#include "../../runtime/src/fs_hle.c"
#include <assert.h>

static const uint8_t fixture[] = {0x10, 0x32, 0x54, 0x76};
int nx_romfs_lookup(const char *path, uint64_t *off, uint64_t *size) {
  if (strcmp(path, "fixture.bin")) return -1;
  *off = 128; *size = sizeof fixture; return 0;
}
int nx_romfs_lookup_alias(const char *path, uint64_t *off, uint64_t *size) {
  (void)path; (void)off; (void)size; return -1;
}
int nx_romfs_read(uint64_t off, void *dst, size_t size) {
  assert(off >= 128 && off - 128 + size <= sizeof fixture);
  memcpy(dst, fixture + off - 128, size); return (int)size;
}

int main(void) {
  assert(nx_mem_init(1u << 20) == 0);
  Ctx c = {0}; c.pc = 0x1000;
  memset(nx_mem + 0x2000, 0xa5, 24);
  c.x[0] = 0x2008; nx_fs_query_rom_cache(&c);
  assert(c.x[0] == 0 && nx_ld64(&c, 0x2008) == 0);
  assert(nx_ld64(&c, 0x2000) == 0xa5a5a5a5a5a5a5a5ull);
  assert(nx_ld64(&c, 0x2010) == 0xa5a5a5a5a5a5a5a5ull);
  // This host backend needs no guest cache; mount/read must work with none.
  strcpy((char *)nx_mem + 0x3000, "content");
  c.x[0] = 0x3000; c.x[1] = 0; c.x[2] = 0; nx_fs_mount_rom(&c);
  assert(c.x[0] == 0);
  strcpy((char *)nx_mem + 0x3100, "content:/fixture.bin");
  c.x[0] = 0x4000; c.x[1] = 0x3100; nx_fs_open(&c);
  assert(c.x[0] == 0);
  uint32_t file = nx_ld32(&c, 0x4000);
  c.x[0] = 0x4010; c.x[1] = file; nx_fs_get_size(&c);
  assert(c.x[0] == 0 && nx_ld64(&c, 0x4010) == sizeof fixture);
  memset(nx_mem + 0x5000, 0xcc, 8);
  c.x[0] = 0x4020; c.x[1] = file; c.x[2] = 0;
  c.x[3] = 0x5000; c.x[4] = sizeof fixture; nx_fs_read_out(&c);
  assert(c.x[0] == 0 && nx_ld64(&c, 0x4020) == sizeof fixture);
  assert(!memcmp(nx_mem + 0x5000, fixture, sizeof fixture));
  assert(nx_ld32(&c, 0x5004) == 0xccccccccu);
  c.x[0] = file; nx_fs_write(&c); assert(c.x[0] == R_PATH_NOT_FOUND);
  c.x[0] = file; nx_fs_close(&c); assert(c.x[0] == 0);
  strcpy((char *)nx_mem + 0x3100, "content:/missing.bin");
  c.x[0] = 0x4000; c.x[1] = 0x3100; nx_fs_open(&c);
  assert(c.x[0] == R_PATH_NOT_FOUND);
  nx_mem_free(); puts("{\"cacheBytes\":0,\"read\":true,\"missingRejected\":true}");
}
