/* Use production store helpers and the real diagnostic implementation.
   Unrelated HLE entry points are dead stripped by the native linker. */
#include "../../runtime/src/overrides.c"
#include "nx_ops.h"
#include <assert.h>
uint64_t nx_w_narr;
int nx_w_narrn;
unsigned long nx_excl_null_n;
/* The optional JS diagnostic export is also exercised by this native fixture. */
extern int nx_write_trace_stack_offset(uint32_t offset);


/* Use a small identity arena; configured pages and their aliases are local.
   Synthetic pointer values are test data, independent of game assets. */
int main(void) {
  assert(nx_mem_init(1u << 26) == 0);
  Ctx c = {0}; c.pc = 0x1000; c.x[30] = 0x2000;
  /* Startup is untraced, and a misaligned request must stay disabled.
     Enabling a valid range starts a fresh history with complete cells. */
  assert(!nx_write_trace_enabled);
  assert(nx_write_trace_config(0x5001, 4096) == -1);
  assert(!nx_write_trace_enabled);
  assert(nx_write_trace_config(0x5000, 8192) == 0);
  /* Spill context must be copied before the writer's stack is reused. */
  c.sp = 0x9000;
  nx_pst32(c.sp + 0x3c, 7);
  assert(nx_write_trace_stack_offset(0x3d) == -1);
  assert(nx_write_trace_stack_offset(0x3c) == 0);

  /* Busy publishing cannot evict a different cell's history. A byte write
     must retain the high bytes of the pointer it modifies. */
  nx_st64(&c, 0x5000, 0x1234567800ull);
  for (unsigned i = 0; i < 10000; i++) nx_st64(&c, 0x5018, i);
  c.pc = 0x1110; nx_st8(&c, 0x5000, 1);
  assert(nx_ld64(&c, 0x5000) == 0x1234567801ull);
  nx_write_trace_dump(0x5000, 8);

  /* A guest alias writes the same physical cell, with its original VA kept
     in the event. SIMD stores retain both halves across the page boundary. */
  nx_alias_map[0] = 0x5000; nx_alias_map[1] = 0x6000;
  c.pc = 0x1120; nx_st16(&c, NX_ALIAS_BASE + 2, 0xabcd);
  assert(nx_ld64(&c, 0x5000) == 0x12abcd7801ull);
  nx_write_trace_dump(0x5000, 8);
  V128 vector = {.d = {0xaaaa, 0xbbbb}};
  c.pc = 0x1130; nx_st128(&c, NX_ALIAS_BASE + 0xff8, vector);
  assert(nx_ld64(&c, 0x5ff8) == 0xaaaa && nx_ld64(&c, 0x6000) == 0xbbbb);
  /* Both destination cells must be reported under their physical addresses.
     The Python assertions check their original SIMD values independently. */
  nx_write_trace_dump(0x5ff8, 16);

  /* Failed CAS must leave no writer event; successful CAS is observed after
     completion, not presented as a speculative ordinary-store intent. */
  c.pc = 0x1140; nx_excl_load(&c, 0x5000, 8);
  nx_pst64(0x5000, 0x2222);
  assert(nx_excl_store(&c, 0x5000, 0x3333, 8) == 1);
  c.pc = 0x1150; nx_excl_load(&c, 0x5000, 8);
  assert(nx_excl_store(&c, 0x5000, 0x4444, 8) == 0);
  nx_write_trace_dump(0x5000, 8);

  /* Completed host spans cover short reads and copies without scanning the
     source or depending on a global byte budget. Sampling never mutates it. */
  c.pc = 0x1160; memset(nx_mem + 0x5030, 0x5a, 16);
  nx_write_trace_span(&c, 0x5030, 0x5030, 16, 2);
  nx_write_trace_dump(0x5030, 16);
  assert(nx_ld64(&c, 0x5030) == 0x5a5a5a5a5a5a5a5aull);
  /* Disabling leaves the last observed guest bytes untouched.
     Subsequent default runs need no game-facing tracing configuration. */
  assert(nx_write_trace_config(0, 0) == 0);
  assert(!nx_write_trace_enabled);
  nx_mem_free();
  puts("{\"publishes\":10000,\"alias\":true,\"simd\":true,\"exclusive\":true,\"hostSpan\":true}");
}
