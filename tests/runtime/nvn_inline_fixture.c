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
  // Exercise the single-bind entry point on the first appended slot.
  // Keep the same guest address as slot 0 to test independent references.
  Ctx bind={0};bind.x[0]=0x3000;bind.x[1]=1;bind.x[2]=4;
  bind.x[3]=0x10000;bind.x[4]=65536;
  assert(nx_nvn_call(&bind,proc_addr(proc_find("nvnCommandBufferBindUniformBuffer"))));
  // The final stage's last legal slot must survive a multi-bind. The
  // following out-of-range record must not overwrite any adjacent field.
  nx_pst64(0x40000,0x10000+240);nx_pst64(0x40008,4);
  bind.x[0]=0x3000;bind.x[1]=5;bind.x[2]=13;bind.x[3]=2;bind.x[4]=0x40000;
  assert(nx_nvn_call(&bind,proc_addr(proc_find("nvnCommandBufferBindUniformBuffers"))));
  nx_pst32(0x20000,0x3e800000);update(240,4);
  NvnUbImage *first=s->inline_uniforms->image;
  nvn_capture_draw(s,0,4,0,3,1,0,0);
  assert(log_callbacks==1);
  // Snapshot reads use the same sequence and retain the selected subrange.
  // No access beyond slot 13 should be accepted by the read API.
  // The original prefix must remain compatible with an older worker.
  // Check both the packet layout and the versioned data reader.
  assert(g_draws[0].ub_addr[1][0]==0x10000);
  assert(g_draws[0].extra_ub[1][0].address==0x10000);
  assert(g_draws[0].extra_ub[5][9].size==4);
  assert(nx_nvn_draw_uniform_read(1,1,4)==65536);
  assert(nx_nvn_draw_uniform_read(1,5,13)==4);
  assert(nx_nvn_draw_uniform_read(1,5,14)==0);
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
  // The command buffer was recreated with slot zero only. Ring reuse
  // must clear both the previous extended address and its snapshot.
  assert(g_draws[0].extra_ub[1][0].address==0);
  assert(nx_nvn_draw_uniform_read(g_draw_seq,1,4)==0);
  // A depth clear can also recycle an occupied draw slot. The old
  // uniform must disappear for both the expired and current sequences.
  const unsigned expired = g_draw_seq + 1 - NVN_DRAW_SLOTS;
  assert(nx_nvn_draw_uniform_read(expired,1,0)==16);
  s->depthsnap=10;
  nvn_capture_depth_clear(s,0.0f);
  assert(nx_nvn_draw_uniform_read(expired,1,0)==0);
  assert(nx_nvn_draw_uniform_read(g_draw_seq,1,0)==0);
  // Inspect the recycled slot directly. No draw resources should remain
  // pinned merely because the replacement record carries no bindings.
  const unsigned slot=(g_draw_seq-1)%NVN_DRAW_SLOTS;
  assert(!g_draw_uniforms[slot][1][0].image);
  assert(!g_draws[slot].ub_addr[1][0]);
  assert(g_inline_failures==0);
  // Directly written UBOs are snapshotted at draw capture. A later guest write
  // in the same buffer must not alter the packet's captured content.
  cb_forget(0x3000);
  s=cb_state(0x3200);
  s->ub_addr[1][0]=0x50000;s->ub_size[1][0]=300;
  for(unsigned i=0;i<300;i++)nx_mem[0x50000+i]=(uint8_t)i;
  nvn_capture_draw(s,0,4,0,3,1,0,0);
  unsigned direct=g_draw_seq;
  assert(nx_nvn_draw_uniform_read(direct,1,0)==300);
  for(unsigned i=0;i<300;i++)assert(g_uniform_scratch[i]==(uint8_t)i);
  NvnUbImage *firstSnap=g_draw_uniforms[(direct-1)%NVN_DRAW_SLOTS][1][0].image;
  assert(firstSnap && firstSnap->serial>0);
  // Unchanged pages are shared, changed pages get a new immutable version.
  nx_mem[0x50000+260]=0x77;
  nvn_capture_draw(s,0,4,0,3,1,0,0);
  unsigned direct2=g_draw_seq;
  NvnUbImage *secondSnap=g_draw_uniforms[(direct2-1)%NVN_DRAW_SLOTS][1][0].image;
  assert(secondSnap && secondSnap!=firstSnap);
  assert(secondSnap->pages[0]==firstSnap->pages[0]);
  assert(secondSnap->pages[1]!=firstSnap->pages[1]);
  memset(nx_mem+0x50000,0xee,300);
  assert(nx_nvn_draw_uniform_read(direct,1,0)==300);
  assert(g_uniform_scratch[0]==0 && g_uniform_scratch[260]==4);
  assert(nx_nvn_draw_uniform_read(direct2,1,0)==300);
  assert(g_uniform_scratch[0]==0 && g_uniform_scratch[260]==0x77);
  puts("{\"versions\":2,\"sharedPages\":true,\"subrange\":true,\"wrap\":true,\"logging\":true,\"directWrite\":true,\"directPageShared\":true}");nx_mem_free();
}
