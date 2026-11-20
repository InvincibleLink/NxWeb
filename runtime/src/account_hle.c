// Host-side nn::account for offline bring-up: exactly one preselected local
// user. The uid is fixed so save paths and settings are stable across runs.
#include "cpu.h"

#define NX_UID_LO 0x9a1b2c3d4e5f6071ull
#define NX_UID_HI 0x1827364554637281ull

static void put_uid(Ctx *c, uint64_t addr) {
  if (!addr) return;
  nx_st64(c, addr, NX_UID_LO);
  nx_st64(c, addr + 8, NX_UID_HI);
}

void nx_account_initialize(Ctx *c) { c->x[0] = 0; }
void nx_account_open_preselected(Ctx *c) {
  uint64_t out = c->x[0];
  if (out) {
    put_uid(c, out);
    nx_st64(c, out + 0x10, 0x1234); /* UserHandle token */
  }
  c->x[0] = 0;
}
void nx_account_get_user_id(Ctx *c) {
  put_uid(c, c->x[0]);
  c->x[0] = 0;
}
void nx_account_list_users(Ctx *c) {
  uint64_t out = c->x[0], uids = c->x[1];
  int32_t max = (int32_t)c->x[2];
  if (out) nx_st32(c, out, max > 0 ? 1 : 0);
  if (max > 0) put_uid(c, uids);
  c->x[0] = 0;
}
