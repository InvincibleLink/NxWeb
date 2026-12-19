// A BC4 block is eight bytes. NVN can address those same bits as one
// RGBA16_UINT pixel. WebGPU needs a separate renderable view in block units.
export const BC4_BLOCK_FORMAT = 'rgba16uint';

export function isBc4BlockTarget(desc, device) {
  // Limit this path to a single 3D slice, never ordinary compressed reads.
  if (desc?.format !== 0x49 || desc.target !== 2 || desc.view?.format !== 0x2c ||
      desc.view.layers !== 1 || desc.view.levels !== 1 || desc.samples > 1 || !device?.features?.has('texture-compression-bc-sliced-3d')) return false;
  const {baseLevel = 0, minLayer = 0} = desc.view;
  return baseLevel < (desc.levels || 1) && minLayer < Math.max(1, desc.depth >> baseLevel);
}

export function bc4BlockTarget(device, volume, view) {
  // Cache per allocation and slice. A different descriptor can name the
  // same slice, and different slices may participate in one submission.
  const {baseLevel = 0, minLayer = 0} = view;
  const key = baseLevel + ':' + minLayer;
  volume.blockTargets ??= new Map();
  if (volume.blockTargets.has(key)) return volume.blockTargets.get(key);

  // A mip smaller than four texels still occupies a full compressed block.
  const width = Math.ceil(Math.max(1, volume.tex.width >> baseLevel) / 4);
  const height = Math.ceil(Math.max(1, volume.tex.height >> baseLevel) / 4);
  const tex = device.createTexture({
    size: [width, height], format: BC4_BLOCK_FORMAT,
    usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC | GPUTextureUsage.COPY_DST,
  });
  // Copies between unrelated formats cannot use copyTextureToTexture.
  // The buffer holds one padded row per block row in either representation.
  const bytesPerRow = Math.ceil(width * 8 / 256) * 256;
  const buffer = device.createBuffer({size: bytesPerRow * height,
    usage: GPUBufferUsage.COPY_SRC | GPUBufferUsage.COPY_DST});
  const staging = {buffer, bytesPerRow, rowsPerImage: height};
  const slice = {texture: volume.tex, mipLevel: baseLevel, origin: [0, 0, minLayer]};
  const extent = [width * 4, height * 4, 1];
  const entry = {
    tex, view: tex.createView(), width, height, format: BC4_BLOCK_FORMAT,
    // Preload untouched blocks for scissored draws. Write back immediately
    // after the pass so later mip producers can sample this same volume.
    loadBlocks(encoder) {
      encoder.copyTextureToBuffer(slice, staging, extent);
      encoder.copyBufferToTexture(staging, {texture: tex}, [width, height, 1]);
    },
    storeBlocks(encoder) {
      encoder.copyTextureToBuffer({texture: tex}, staging, [width, height, 1]);
      encoder.copyBufferToTexture(staging, slice, extent);
    },
  };
  volume.blockTargets.set(key, entry);
  return entry;
}
