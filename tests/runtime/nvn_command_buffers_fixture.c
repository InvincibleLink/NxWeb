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
// A numeric offset can name unrelated shaders in separate memory pools.
// Register both before recording so resolution cannot rely on insertion order.
static void test_shader_pool_offsets(void) {
  const uint64_t tables=0x170000, control=0x180000, offset=0x100;
  const uint64_t pools[]={0x210000,0x310000};
  const uint32_t magic=0x12345678, size=0x80;
  memcpy(nx_mem+control+0x704,&size,sizeof size);
  memcpy(nx_mem+tables,&offset,sizeof offset);
  memcpy(nx_mem+tables+8,&control,sizeof control);
  for(unsigned i=0;i<2;i++) {
    call("nvnMemoryPoolBuilderSetStorage",0x190000,pools[i],0x800,0,0);
    call("nvnMemoryPoolInitialize",0x1a0000+i*0x100,0x190000,0,0,0);
    memcpy(nx_mem+pools[i]+offset,&magic,sizeof magic);
    nx_mem[pools[i]+offset+4]=(uint8_t)i;
  }
  // Distinct programs must select their own nearest matching allocation,
  // even when the control header and the relative offset are identical.
  const unsigned start=g_shader_key_count;
  for(unsigned i=0;i<2;i++) {
    call("nvnProgramSetShaders",pools[i]+0x800,1,tables,0,0);
    assert(g_shader_keys[start+i].code==pools[i]+offset);
  }
  assert(memcmp(g_shader_keys[start].key,g_shader_keys[start+1].key,32)!=0);

  // Offset zero is a valid first shader. Its address must survive even
  // when the program is allocated next to a different shader pool.
  const uint64_t base=call("nvnMemoryPoolGetBufferAddress",0x1a0000,0,0,0,0);
  assert(base==pools[0]);
  memcpy(nx_mem+base,&magic,sizeof magic);
  memcpy(nx_mem+tables,&base,sizeof base);
  // A large pool has an SBF header at the same numeric offset. A valid
  // absolute address must take priority over that coincidental match.
  call("nvnMemoryPoolBuilderSetStorage",0x190000,pools[1],base+size,0,0);
  call("nvnMemoryPoolInitialize",0x1a0100,0x190000,0,0,0);
  memcpy(nx_mem+pools[1]+base,&magic,sizeof magic);
  call("nvnProgramSetShaders",pools[1]+base+0x800,1,tables,0,0);
  assert(g_shader_keys[start+2].code==base);
  assert(!call("nvnMemoryPoolGetBufferAddress",0x1a0300,0,0,0,0));
}

// The combined table crosses the original 16-slot packet boundary.
// Test the guest bind calls and wire offsets separately from the JS decoder.
static void test_high_textures(void) {
  const uint64_t cb=0x150000, handles=0x160000;
  const unsigned start=g_draw_seq;
  nx_pst64(handles,0x201);
  nx_pst64(handles+8,0x100000202ull);
  call("nvnCommandBufferBindTextures",cb,1,15,2,handles);
  call("nvnCommandBufferBindTexture",cb,5,31,0x203,0);
  // Freeze a nonzero serial without relying on a texture registry fixture.
  assert(NVN_TEX_PER_STAGE>=32);
  cb_state(cb)->texsnap[1][16]=78;
  call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  call("nvnCommandBufferBindTexture",cb,1,16,0,0);
  call("nvnCommandBufferDrawArrays",cb,4,0,3,0);
  // Rebinding must leave the previous packet and adjacent stages intact.
  const NvnDrawPacket *d=&g_draws[start];
  assert(d->tex[1][15]==0x201 && !d->tex[2][0]);
  assert(d->extra_tex[1][0]==0x100000202ull && d->extra_texsnap[1][0]==78);
  assert(d->extra_tex[5][15]==0x203);
  assert(!d[1].extra_tex[1][0] && !d[1].extra_texsnap[1][0]);
}

static void test_indexed_draw_variants(void) {
  const uint64_t cb=0x1b0000;
  const unsigned start=g_draw_seq;
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;
  uint64_t a=proc_addr(proc_find("nvnCommandBufferDrawElementsBaseVertex"));
  c.x[0]=cb;c.x[1]=4;c.x[2]=1;c.x[3]=6;c.x[4]=0x1234;c.x[5]=7;
  assert(nx_nvn_call(&c,a));
  const NvnDrawPacket *d=&g_draws[start];
  assert(d->indexed==1 && d->prim==4 && d->itype==1 && d->count==6 &&
         d->instances==1 && d->first==7 && d->index_addr==0x1234);
  a=proc_addr(proc_find("nvnCommandBufferDrawElementsInstanced"));
  c.x[0]=cb;c.x[1]=4;c.x[2]=2;c.x[3]=9;c.x[4]=0x5678;c.x[5]=3;c.x[6]=1;c.x[7]=42;
  assert(nx_nvn_call(&c,a));
  d=&g_draws[start+1];
  assert(d->indexed==1 && d->prim==4 && d->itype==2 && d->count==9 &&
         d->first==3 && d->instances==42 && d->index_addr==0x5678);
  call("nvnCommandBufferFinalize",cb,0,0,0,0);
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
  test_high_textures();
  test_indexed_draw_variants();
  test_shader_pool_offsets();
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
