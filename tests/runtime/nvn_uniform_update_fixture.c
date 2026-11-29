#include "../../runtime/src/nvn_hle.c"
#include <assert.h>

static void update(uint64_t buf,uint64_t bufsz,uint64_t offset,uint64_t n,uint64_t source) {
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;
  c.x[0]=0x3000;c.x[1]=buf;c.x[2]=bufsz;c.x[3]=offset;c.x[4]=n;c.x[5]=source;
  assert(nx_nvn_call(&c,proc_addr(proc_find("nvnCommandBufferUpdateUniformBuffer"))));
}
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  memset(nx_mem+0x10000,0x55,1024);memset(nx_mem+0x20000,0xe7,1024);
  for(unsigned i=0;i<16;i++)nx_mem[0x20000+i]=(uint8_t)i;
  update(0x10000,512,32,16,0x20000);
  for(unsigned i=0;i<1024;i++)assert(nx_mem[0x10000+i]==(i>=32&&i<48?i-32:0x55));
  // A zero-length update and an out-of-range offset must leave all bytes intact.
  update(0x10000,512,64,0,0x20000);
  update(0x10000,512,504,16,0x20000);
  for(unsigned i=0;i<1024;i++)assert(nx_mem[0x10000+i]==(i>=32&&i<48?i-32:0x55));
  puts("{\"bytes\":16,\"bufferBytes\":512,\"guards\":true}");nx_mem_free();
}
