// Ask only for capabilities advertised by this adapter. NVN uses BC, filtered
// HDR, packed HDR render targets and component-swizzled texture views.
export function requestGameDevice(adapter) {
  const requiredFeatures = ['texture-compression-bc', 'float32-filterable',
                            'rg11b10ufloat-renderable', 'float32-blendable']
    .filter((feature) => adapter.features.has(feature));
  // Native normalized targets use float32 copies for filtered reads.
  if (requiredFeatures.includes('float32-filterable') && adapter.features.has('texture-formats-tier1'))
    requiredFeatures.push('texture-formats-tier1');
  // BC volume textures require both capabilities on the same device.
  if (requiredFeatures.includes('texture-compression-bc') &&
      adapter.features.has('texture-compression-bc-sliced-3d'))
    requiredFeatures.push('texture-compression-bc-sliced-3d');
  for (const feature of adapter.features)
    if (feature.endsWith('texture-component-swizzle')) requiredFeatures.push(feature);
  return adapter.requestDevice({ requiredFeatures, requiredLimits: {
    maxSampledTexturesPerShaderStage: adapter.limits.maxSampledTexturesPerShaderStage,
    maxSamplersPerShaderStage: adapter.limits.maxSamplersPerShaderStage,
    maxColorAttachmentBytesPerSample: adapter.limits.maxColorAttachmentBytesPerSample,
    maxStorageBuffersPerShaderStage: adapter.limits.maxStorageBuffersPerShaderStage,
  } });
}
