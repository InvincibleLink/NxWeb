// Ask only for capabilities advertised by this adapter. NVN uses BC, filtered
// HDR, packed HDR render targets and component-swizzled texture views.
export function requestGameDevice(adapter) {
  const requiredFeatures = ['texture-compression-bc', 'float32-filterable',
                            'rg11b10ufloat-renderable', 'float32-blendable']
    .filter((feature) => adapter.features.has(feature));
  for (const feature of adapter.features)
    if (feature.endsWith('texture-component-swizzle')) requiredFeatures.push(feature);
  return adapter.requestDevice({ requiredFeatures, requiredLimits: {
    maxSampledTexturesPerShaderStage: adapter.limits.maxSampledTexturesPerShaderStage,
    maxSamplersPerShaderStage: adapter.limits.maxSamplersPerShaderStage,
    maxColorAttachmentBytesPerSample: adapter.limits.maxColorAttachmentBytesPerSample,
  } });
}
