#include "../../runtime/src/nvn_hle.c"
#include <assert.h>

static uint64_t call(const char *name,uint64_t a0,uint64_t a1,uint64_t a2,uint64_t a3,float f0,float f1) {
  Ctx c={0};c.pc=0x1000;c.x[30]=0x2000;
  c.x[0]=a0;c.x[1]=a1;c.x[2]=a2;c.x[3]=a3;c.v[0].fs[0]=f0;c.v[1].fs[0]=f1;
  assert(nx_nvn_call(&c,proc_addr(proc_find(name))));return c.x[0];
}
#define CALL(name,a,b,c,d) call(name,a,b,c,d,0,0)
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  memset(nx_mem+0x3000,0x55,96);memset(nx_mem+0x4000,0x77,96);
  CALL("nvnSamplerBuilderSetDevice",0x3000,0xabcdef,0,0);
  CALL("nvnSamplerBuilderSetDefaults",0x3000,0,0,0);
  CALL("nvnSamplerBuilderSetMinMagFilter",0x3000,3,1,0);
  CALL("nvnSamplerBuilderSetWrapMode",0x3000,6,0,1);
  call("nvnSamplerBuilderSetLodClamp",0x3000,0,0,0,2,3);
  call("nvnSamplerBuilderSetMaxAnisotropy",0x3000,0,0,0,4,0);
  memcpy(nx_mem+0x4000,nx_mem+0x3000,96);
  // Alter the source after copying: a pointer-keyed side table loses the copy.
  CALL("nvnSamplerBuilderSetDefaults",0x3000,0,0,0);
  memset(nx_mem+0x5000,0xa5,64);
  assert(CALL("nvnSamplerInitialize",0x5000,0x4000,0,0)==1);
  memset(nx_mem+0x4000,0,96);
  CALL("nvnSamplerPoolRegisterSampler",0x8000,7,0x5000,0);
  assert(nx_nvn_smp_desc(7));
  assert(g_smp_desc[0]==3 && g_smp_desc[1]==1);
  assert(g_smp_desc[2]==6 && g_smp_desc[3]==0 && g_smp_desc[4]==1);
  float value;memcpy(&value,g_smp_desc+8,4);assert(value==2);
  memcpy(&value,g_smp_desc+9,4);assert(value==3);
  memcpy(&value,g_smp_desc+11,4);assert(value==4);
  CALL("nvnSamplerGetLodClamp",0x5000,0x9000,0x9004,0);
  memcpy(&value,nx_mem+0x9000,4);assert(value==2);
  // The 48-byte sampler allocation must not overwrite its following canary.
  assert(nx_mem[0x5000+48]==0xa5);
  CALL("nvnSamplerBuilderSetDefaults",0x3000,0,0,0);
  assert(CALL("nvnSamplerBuilderGetDevice",0x3000,0,0,0)==0xabcdef);
  memcpy(nx_mem+0x6000,nx_mem+0x3000,96);
  CALL("nvnSamplerPoolRegisterSamplerBuilder",0x8000,8,0x6000,0);
  assert(nx_nvn_smp_desc(8) && g_smp_desc[0]==4);
  puts("{\"copiedBuilder\":true,\"lod\":[2,3],\"device\":true,\"getters\":true}");nx_mem_free();
}
