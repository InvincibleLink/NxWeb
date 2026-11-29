#include <stdio.h>
#include <stdarg.h>
#include <assert.h>
static int fixture_fprintf(FILE *stream,const char *format,...);
#ifndef NXWEB_NVN_SOURCE
#define NXWEB_NVN_SOURCE "../../runtime/src/nvn_hle.c"
#endif
#define fprintf fixture_fprintf
#include NXWEB_NVN_SOURCE
#undef fprintf
static unsigned log_callbacks;
static int fixture_fprintf(FILE *stream,const char *format,...) {
  if (strstr(format,"[draw-input]")) {
    // A stdio proxy can service snapshot reads on the runtime worker before
    // returning. Re-enter the real reader, as that worker does, to test this.
    assert(nx_nvn_draw_uniform_read(1,1,0)==65536);log_callbacks++;return 0;
  }
  va_list args;va_start(args,format);int result=vfprintf(stream,format,args);va_end(args);return result;
}

static void update(unsigned offset, unsigned bytes) {
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;
  c.x[0]=0x3000;c.x[1]=0x10000;c.x[2]=65536;c.x[3]=offset;c.x[4]=bytes;c.x[5]=0x20000;
  assert(nx_nvn_call(&c,proc_addr(proc_find("nvnCommandBufferUpdateUniformBuffer"))));
}
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  memset(nx_mem+0x10000,0x55,65536);
  NvnCbState *s=cb_state(0x3000);
  uint32_t descriptor[24]={0};descriptor[5]=2;descriptor[9]=2;descriptor[15]=1;
  s->rtsnap[0]=snap_intern_words(descriptor);
  s->ub_addr[1][0]=0x10000;s->ub_size[1][0]=65536;
  nx_pst32(0x20000,0x3e800000);update(240,4);
  NvnUbImage *first=s->inline_uniforms->image;
  nvn_capture_draw(s,0,4,0,3,1,0,0);
  assert(log_callbacks==1);
  s->rtsnap[0]=0;
  nx_pst32(0x20000,0x3f000000);update(240,4);
  NvnUbImage *second=s->inline_uniforms->image;
  assert(first!=second && first->pages[0]!=second->pages[0]);
  assert(first->pages[1]==second->pages[1]);
  nx_pst32(0x10000+272,0x11223344);
  nvn_capture_draw(s,0,4,0,3,1,0,0);
  // Both source and GPU-address memory can be reused before host replay.
  nx_pst32(0x20000,0);nx_pst32(0x10000+240,0);
  cb_forget(0x3000);
  assert(nx_nvn_draw_uniform_read(1,1,0)==65536);
  uint32_t v;memcpy(&v,g_uniform_scratch+240,4);assert(v==0x3e800000);
  assert(nx_nvn_draw_uniform_read(2,1,0)==65536);
  memcpy(&v,g_uniform_scratch+240,4);assert(v==0x3f000000);
  memcpy(&v,g_uniform_scratch+272,4);assert(v==0x11223344);
  assert(g_uniform_scratch[239]==0x55 && g_uniform_scratch[244]==0x55);
  assert(nx_nvn_draw_uniform_read(1,0,0)==0);
  // A subrange spanning page boundaries keeps its exact byte offset.
  s=cb_state(0x3000);s->ub_addr[1][0]=0x10000+250;s->ub_size[1][0]=16;
  for(unsigned i=0;i<8;i++)nx_mem[0x20000+i]=(uint8_t)(10+i);
  update(254,8);nvn_capture_draw(s,0,4,0,3,1,0,0);
  assert(nx_nvn_draw_uniform_read(3,1,0)==16);
  for(unsigned i=0;i<8;i++)assert(g_uniform_scratch[4+i]==10+i);
  // Ring wrap releases old references; old sequence IDs cannot read new data.
  for(unsigned i=0;i<NVN_DRAW_SLOTS;i++)nvn_capture_draw(s,0,4,0,3,1,0,0);
  assert(nx_nvn_draw_uniform_read(1,1,0)==0);
  assert(nx_nvn_draw_uniform_read(g_draw_seq,1,0)==16);
  assert(g_inline_failures==0);
  cb_forget(0x3000);
  puts("{\"versions\":2,\"sharedPages\":true,\"subrange\":true,\"wrap\":true,\"logging\":true}");nx_mem_free();
}
