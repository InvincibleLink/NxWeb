// Verify command-buffer state identity through the real NVN dispatcher.
#include "../../runtime/src/nvn_hle.c"
#include <assert.h>
#include <pthread.h>

static uint64_t call(const char *name,uint64_t a0,uint64_t a1,uint64_t a2,uint64_t a3,uint64_t a4) {
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;
  c.x[0]=a0;c.x[1]=a1;c.x[2]=a2;c.x[3]=a3;c.x[4]=a4;
  assert(nx_nvn_call(&c,proc_addr(proc_find(name))));return c.x[0];
}
static void *worker(void *arg) {
  unsigned thread=(unsigned)(uintptr_t)arg;
  for(unsigned i=0;i<128;i++) {
    uint64_t cb=0x800000+thread*0x100000+i*0x100;
    NvnCbState *s=cb_state(cb);assert(s->cb==cb);s->prog=cb+0x10;
  }
  return NULL;
}
// Bind once, then edit the source and switch command buffers. Each packet
// must contain the state at bind time, even when the descriptor is reused.
static void test_depth_packets(void) {
  const uint64_t cb=0x120000, other=0x130000, st=0x140000;
  const unsigned start=g_draw_seq;
  // SetDefaults enables depth writes but leaves testing off. Enabling
  // the test later must not affect the descriptor already bound to cb.
  call("nvnDepthStencilStateSetDefaults",st,0,0,0,0);
  call("nvnCommandBufferBindDepthStencilState",cb,st,0,0,0);
  call("nvnDepthStencilStateSetDepthTestEnable",st,1,0,0,0);
  call("nvnDepthStencilStateSetDepthFunc",st,5,0,0,0);
  call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  call("nvnCommandBufferDrawArrays",other,4,0,3,0);
  assert(g_draws[start].depth_flags==(NVN_DEPTH_BOUND|10));
  assert(!g_draws[start+1].depth_flags);

  // Inject an existing attachment serial to isolate the clear ABI from
  // texture allocation. A stencil-only clear consumes no depth ring slot.
  cb_state(cb)->depthsnap=42;
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;c.x[0]=cb;c.v[0].fs[0]=0.25f;
  uint64_t clear=proc_addr(proc_find("nvnCommandBufferClearDepthStencil"));
  assert(nx_nvn_call(&c,clear));
  assert(g_draw_seq==start+2);
  // The dispatcher overwrites x0 with the return value. Restore the CB
  // for the next command, leaving the separate floating argument intact.
  c.x[0]=cb;c.x[1]=1;
  assert(nx_nvn_call(&c,clear));
  const NvnDrawPacket *d=&g_draws[start+2];
  assert(d->seq==start+3 && d->depth_flags==NVN_DEPTH_CLEAR);
  assert(d->depthsnap==42 && d->depth_clear==0.25f && !d->count && !d->prog);

  // Verify a subsequent draw neither inherits nor consumes the clear.
  // Rebinding the edited descriptor now enables greater with writes.
  call("nvnCommandBufferBindDepthStencilState",cb,st,0,0,0);
  call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  assert(g_draws[start+3].depth_flags==(NVN_DEPTH_BOUND|23));
  // Descriptor pointers do not carry texture-handle metadata. The low
  // word here names the valid descriptor above. Truncating this address
  // would silently rebind it and make a bad pointer look successful.
  call("nvnCommandBufferBindDepthStencilState",cb,st+(1ull<<32),0,0,0);
  call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  assert(!g_draws[start+4].depth_flags);
  // The failed bind must not mutate the prior ring entry. A worker
  // may still be reading that packet asynchronously at this point.
  assert(g_draws[start+3].depth_flags==(NVN_DEPTH_BOUND|23));
  call("nvnCommandBufferFinalize",cb,0,0,0,0);
  call("nvnCommandBufferFinalize",other,0,0,0,0);
}
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  for(unsigned i=0;i<1024;i++) {
    uint64_t cb=0x100000+i*0x100;
    assert(call("nvnCommandBufferInitialize",cb,0,0,0,0)==1);
    call("nvnCommandBufferBindProgram",cb,0x300000+i,0,0,0);
    call("nvnCommandBufferBindUniformBuffer",cb,1,0,0x400000+i*256,256);
    call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  }
  for(unsigned i=0;i<1024;i++) {
    const NvnDrawPacket *d=&g_draws[i%NVN_DRAW_SLOTS];
    assert(d->cb==0x100000+i*0x100);
    assert(d->prog==0x300000+i);
    assert(d->ub_addr[1][0]==0x400000+i*256);
    call("nvnCommandBufferFinalize",0x100000+i*0x100,0,0,0,0);
  }
  assert(call("nvnCommandBufferInitialize",0x100000,0,0,0,0)==1);
  assert(cb_state(0x100000)->prog==0 && cb_state(0x100000)->ub_addr[1][0]==0);
  call("nvnCommandBufferFinalize",0x100000,0,0,0,0);
  test_depth_packets();
  pthread_t threads[4];
  for(unsigned t=0;t<4;t++)assert(pthread_create(&threads[t],NULL,worker,(void *)(uintptr_t)t)==0);
  for(unsigned t=0;t<4;t++)assert(pthread_join(threads[t],NULL)==0);
  for(unsigned t=0;t<4;t++)for(unsigned i=0;i<128;i++) {
    uint64_t cb=0x800000+t*0x100000+i*0x100;
    assert(cb_state(cb)->prog==cb+0x10);
    call("nvnCommandBufferFinalize",cb,0,0,0,0);
  }
  puts("{\"buffers\":1024,\"threads\":4,\"reused\":true}");nx_mem_free();
}
