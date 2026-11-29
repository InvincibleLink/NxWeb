// Run the actual dispatcher and reuse the guest texture after recording a write.
#include "../../runtime/src/nvn_hle.c"
#include <assert.h>

static uint64_t call(const char *name, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
  Ctx c={0}; c.pc=0x1000; c.x[30]=0x2000;
  c.x[0]=a0;c.x[1]=a1;c.x[2]=a2;c.x[3]=a3;
  assert(nx_nvn_call(&c,proc_addr(proc_find(name))));return c.x[0];
}
static void texture(uint32_t width, uint32_t format) {
  call("nvnTextureBuilderSetDefaults",0x3000,0,0,0);
  call("nvnTextureBuilderSetSize3D",0x3000,width,width,4);
  call("nvnTextureBuilderSetTarget",0x3000,4,0,0);
  call("nvnTextureBuilderSetLevels",0x3000,4,0,0);
  call("nvnTextureBuilderSetFormat",0x3000,format,0,0);
  call("nvnTextureBuilderSetStorage",0x3000,0x2000,0,0);
  assert(call("nvnTextureInitialize",0x4000,0x3000,0,0)==1);
}
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  call("nvnMemoryPoolBuilderSetDefaults",0x1000,0,0,0);
  call("nvnMemoryPoolBuilderSetStorage",0x1000,0x100000,0x1000000,0);
  assert(call("nvnMemoryPoolInitialize",0x2000,0x1000,0,0)==1);
  texture(64,0x25);
  call("nvnTextureViewSetDefaults",0x5000,0,0,0);
  call("nvnTextureViewSetLevels",0x5000,2,1,0);
  call("nvnTextureViewSetLayers",0x5000,3,1,0);
  int32_t region[6]={0,0,0,4,4,1};memcpy(nx_mem+0x6000,region,sizeof region);
  call("nvnTextureWriteTexels",0x4000,0x5000,0x6000,0x7000);
  assert(sizeof(NvnWriteTexels)==72);
  NvnWriteTexels *w=&g_tex_writes[0];
  assert(w->level==2 && w->layer==3);
  uint32_t record[18],snapshot[24];memcpy(record,w,sizeof record);
  assert(record[0]==1 && record[11]!=0);
  texture(128,0x44);memset(nx_mem+0x5000,0,16);
  assert(tex_snap_read(record[11],snapshot));
  assert(snapshot[4]==0x25 && snapshot[6]==64 && snapshot[7]==64);
  assert(snapshot[15]==2 && snapshot[17]==3);
  puts("{\"size\":72,\"level\":2,\"layer\":3,\"width\":64,\"published\":1}");
  nx_mem_free();
}
