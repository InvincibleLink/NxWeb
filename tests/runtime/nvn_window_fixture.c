// Exercise the actual NVN entry dispatcher, opaque guest objects and snapshots.
#include "../../runtime/src/nvn_hle.c"
#include <assert.h>

static uint64_t call(const char *name, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
  Ctx c = {0}; c.pc = 0x1000; c.x[30] = 0x2000;
  c.x[0] = a0; c.x[1] = a1; c.x[2] = a2; c.x[3] = a3;
  assert(nx_nvn_call(&c, proc_addr(proc_find(name)))); return c.x[0];
}
// SetCrop takes four scalars after the window. Keep x4 independent
// from the width so a truncated dispatch cannot pass this test.
static void set_crop(unsigned x, unsigned y, unsigned width, unsigned height) {
  Ctx c = {0};
  c.x[0] = 0x7000;
  c.x[1] = x; c.x[2] = y; c.x[3] = width; c.x[4] = height;
  assert(nx_nvn_call(&c, proc_addr(proc_find("nvnWindowSetCrop"))));
}

static void texture(uint64_t object, uint32_t format, uint32_t width, uint32_t height, uint64_t offset) {
  call("nvnTextureBuilderSetDefaults",0x3000,0,0,0);
  call("nvnTextureBuilderSetSize2D",0x3000,width,height,0);
  call("nvnTextureBuilderSetFormat",0x3000,format,0,0);
  call("nvnTextureBuilderSetStorage",0x3000,0x2000,offset,0);
  assert(call("nvnTextureInitialize",object,0x3000,0,0)==1);
}
int main(void) {
  assert(nx_mem_init(1u<<26)==0);
  call("nvnMemoryPoolBuilderSetDefaults",0x1000,0,0,0);
  call("nvnMemoryPoolBuilderSetStorage",0x1000,0x100000,0x1000000,0);
  assert(call("nvnMemoryPoolInitialize",0x2000,0x1000,0,0)==1);
  for(unsigned i=0;i<4;i++) {
    texture(0x4000+i*0x200,0x25,32,32,i*0x10000);
    nx_pst64(0x6000+i*8,0x4000+i*0x200);
  }
  call("nvnWindowBuilderSetDefaults",0x5000,0,0,0);
  call("nvnWindowBuilderSetNativeWindow",0x5000,0xabcdef,0,0);
  call("nvnWindowBuilderSetTextures",0x5000,2,0x6000,0);
  // The setter owns its array, and Initialize accepts a copied builder.
  memset(nx_mem+0x6000,0,32);
  memcpy(nx_mem+0x5100,nx_mem+0x5000,sizeof(NvnWinBuilderState));
  assert(call("nvnWindowInitialize",0x7000,0x5100,0,0)==1);
  call("nvnWindowBuilderSetDefaults",0x5000,0,0,0);
  memset(nx_mem+0x5100,0,sizeof(NvnWinBuilderState));
  assert(call("nvnWindowGetNativeWindow",0x7000,0,0,0)==0xabcdef);
  assert(call("nvnWindowGetNumTextures",0x7000,0,0,0)==2);

  // A registered 1280x720 RGB10A2 decoy must never replace a real window image.
  texture(0x4800,0x3d,1280,720,0x100000);
  call("nvnTexturePoolRegisterTexture",0x8000,512,0x4800,0);
  call("nvnQueuePresentTexture",0xdead,0x7000,0,0);
  assert(g_present_storage==0x100000 && g_present_w==32 && g_present_h==32);
  // The default rectangle covers the entire image. A change must not
  // retroactively affect an image already presented to the worker.
  call("nvnWindowGetCrop",0x7000,0xb000,0,0);
  assert(nx_phys32(0xb008)==32 && nx_phys32(0xb00c)==32);
  set_crop(2,3,16,9);
  call("nvnWindowGetCrop",0x7000,0xb000,0,0);
  assert(nx_phys32(0xb000)==2 && nx_phys32(0xb004)==3);
  assert(nx_phys32(0xb008)==16 && nx_phys32(0xb00c)==9);
  assert(nx_nvn_present_crop()==0);
  // Overflow and negative coordinates must preserve the last valid crop.
  set_crop(31,0,2,1);
  set_crop(UINT32_MAX,0,2,1);
  uint32_t words[24];
  assert(tex_snap_read(nx_nvn_present_snapshot(),words));
  assert(((uint64_t)words[1]<<32|words[0])==g_present_storage);
  call("nvnWindowPresentTexture",0x7000,1,0,0);
  assert(nx_nvn_present_crop()==0x0009001000030002ull);
  assert(g_present_storage==0x110000 && g_present_w==32 && g_present_h==32);
  for(unsigned i=0;i<3;i++) {
    assert(call("nvnQueueAcquireTexture",0xdead,0x7000,0x9000,0)==0);
    assert(nx_phys32(0x9000)==i%2);
  }
  assert(call("nvnWindowAcquireTexture",0x7000,0xa000,0x9000,0)==0);
  assert(nx_phys32(0x9000)==1);

  for(unsigned i=0;i<4;i++) nx_pst64(0x6000+i*8,0x4000+i*0x200);
  call("nvnWindowBuilderSetTextures",0x5000,4,0x6000,0);
  assert(call("nvnWindowInitialize",0x7800,0x5000,0,0)==1);
  for(unsigned i=0;i<5;i++) {
    assert(call("nvnQueueAcquireTexture",0xdead,0x7800,0x9000,0)==0);
    assert(nx_phys32(0x9000)==i%4);
  }
  // Windows sharing textures still own independent display rectangles.
  call("nvnQueuePresentTexture",0xdead,0x7800,0,0);
  assert(nx_nvn_present_crop()==0);
  call("nvnWindowFinalize",0x7800,0,0,0);
  assert(call("nvnQueueAcquireTexture",0xdead,0x7800,0x9000,0)==1);
  puts("{\"storage\":[1048576,1114112],\"success\":0,\"nativeError\":1,\"copiedArray\":true}");
  nx_mem_free();
}
