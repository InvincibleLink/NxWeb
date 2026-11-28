import { test, expect } from '@playwright/test';

test('NVN CPU texel writes preserve 3D texture depth', async ({ page }) => {
  await page.goto('/health');
  const r = await page.evaluate(async () => {
    const { NvnReplayer } = await import('/runtime/web/nvn-replay.js');
    const adapter = await navigator.gpu.requestAdapter();
    const device = await adapter.requestDevice();
    const errors = [];
    device.addEventListener('uncapturederror', (e) => errors.push(e.error.message));
    const heap = new Uint8Array(16384);
    const desc = new Uint32Array(heap.buffer, 256, 24);
    desc[0] = 8192; desc[4] = 0x25; desc[5] = 2;
    desc[6] = desc[7] = desc[8] = 4; desc[9] = 3;
    const record = new Uint32Array(heap.buffer, 512, 20);
    record[1] = 128;
    record[8] = record[9] = record[10] = 4;
    record[12] = 4096; record[14] = 16; record[16] = 64;
    for (let i = 0; i < 64; i++) heap.set([10, 20, Math.floor(i / 16) * 10, 255], 4096 + i * 4);
    const module = { HEAPU8: heap, _nx_nvn_tex_write_addr: () => 512,
      _nx_nvn_tex_write_count: () => 1, _nx_nvn_tex_write_size: () => 80,
      _nx_nvn_tex_write_cap: () => 1, _nx_nvn_tex_ptr_desc: () => 1,
      _nx_nvn_tex_scratch: () => 256, _nx_nvn_mem_addr: () => 0, _nx_nvn_g2p: (lo) => lo };
    const replay = new NvnReplayer({ getModule: () => module });
    replay.drainWrites(device);
    const entry = [...replay.store.values()][0];
    replay.textureDesc = () => ({ view: { baseLevel: 0, minLayer: 3 } });
    const attachment = replay.attachmentView(entry, 1);
    const buffer = device.createBuffer({ size: 2048,
      usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToBuffer({ texture: entry.tex, origin: [0, 0, 3] },
      { buffer, bytesPerRow: 256 }, [4, 4, 1]);
    encoder.beginRenderPass({ colorAttachments: [{ view: attachment, depthSlice: 3,
      clearValue: { r: 0.25, g: 0.5, b: 1, a: 1 }, loadOp: 'clear', storeOp: 'store' }] }).end();
    encoder.copyTextureToBuffer({ texture: entry.tex, origin: [0, 0, 3] },
      { buffer, offset: 1024, bytesPerRow: 256 }, [4, 4, 1]);
    device.queue.submit([encoder.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const mapped = buffer.getMappedRange();
    const pixel = [...new Uint8Array(mapped, 0, 4)];
    const rendered = [...new Uint8Array(mapped, 1024, 4)];
    const result = { errors, pixel, dimension: entry.tex.dimension,
      depth: entry.tex.depthOrArrayLayers, writes: replay.writesApplied, rendered };
    buffer.unmap(); buffer.destroy(); entry.tex.destroy(); device.destroy();
    return result;
  });
  expect(r.errors).toEqual([]);
  expect(r.dimension).toBe('3d');
  expect(r.depth).toBe(4);
  expect(r.pixel).toEqual([10, 20, 30, 255]);
  expect(r.writes).toBe(1);
  expect(r.rendered).toEqual([64, 128, 255, 255]);
});
