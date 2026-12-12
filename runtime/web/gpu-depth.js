// R16_UNORM can supply a comparison sampler in NVN. Its WebGPU color
// allocation cannot be reinterpreted as depth. Transfer the actual red
// values through frag_depth, keeping the source available to color readers.
export class DepthCopies {
  constructor() {
    // The source allocation owns the cached destination. A replacement
    // texture never inherits a stale copy, even at the same guest address.
    this.entries = new WeakMap();
    this.copies = 0;
  }

  createPipeline(device) {
    // Use integer coordinates and textureLoad. Filtering would change the
    // stored shadow values before the guest applies its own comparison.
    const module = device.createShaderModule({ code: `
      @group(0) @binding(0) var image: texture_2d<f32>;
      @vertex fn vs(@builtin(vertex_index) i:u32) -> @builtin(position) vec4<f32> {
        let p = array<vec2<f32>,3>(vec2(-1.,-1.),vec2(3.,-1.),vec2(-1.,3.));
        return vec4(p[i],0.,1.);
      }
      @fragment fn fs(@builtin(position) p:vec4<f32>) -> @builtin(frag_depth) f32 {
        return textureLoad(image, vec2<i32>(p.xy), 0).r;
      }` });
    // No color attachments participate in this pass. Always write the
    // source value, even where it equals the depth clear value.
    return device.createRenderPipeline({
      layout: 'auto', vertex: { module, entryPoint: 'vs' },
      fragment: { module, entryPoint: 'fs', targets: [] },
      depthStencil: { format: 'depth16unorm', depthCompare: 'always', depthWriteEnabled: true },
    });
  }

  allocate(device, src) {
    // The guest producer stores normalized 16-bit values. Choose D16
    // for the comparison texture. Precision is limited by the existing
    // R16Float color representation used by the replay store.
    const tex = device.createTexture({
      size: [src.width, src.height, src.depthOrArrayLayers],
      mipLevelCount: src.mipLevelCount, format: 'depth16unorm',
      usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING,
    });
    // Cache the one-layer views used by each conversion pass independently
    // from the array views used for sampling. All planes share one allocation.
    const planes = [];
    for (let mip = 0; mip < src.mipLevelCount; mip++) {
      for (let layer = 0; layer < src.depthOrArrayLayers; layer++) {
        // The shader reads mip zero relative to this view. Selecting
        // one layer here avoids sampling the first slice repeatedly.
        const view = { dimension: '2d', baseMipLevel: mip, mipLevelCount: 1,
                       baseArrayLayer: layer, arrayLayerCount: 1 };
        const group = device.createBindGroup({ layout: this.pipeline.getBindGroupLayout(0),
          entries: [{ binding: 0, resource: src.createView(view) }] });
        planes.push({ group, view: tex.createView(view) });
      }
    }
    return { tex, planes, depth: true, width: src.width, height: src.height, format: tex.format };
  }

  encode(device, encoder, src) {
    // One replay instance owns one WebGPU device. Delay compilation
    // until the first reflected comparison actually needs a copy.
    if (!this.pipeline) this.pipeline = this.createPipeline(device);
    let entry = this.entries.get(src);
    if (!entry) {
      entry = this.allocate(device, src);
      this.entries.set(src, entry);
    }
    // A source may have changed in an earlier pass in this very encoder.
    // Refresh its contents before the consumer begins. Reuse only allocation
    // and bindings across passes, never assume matching addresses imply freshness.
    for (const plane of entry.planes) {
      // Render into the whole subresource. The pass default viewport
      // follows the selected mip, including the final one-texel level.
      const pass = encoder.beginRenderPass({ colorAttachments: [],
        depthStencilAttachment: { view: plane.view, depthClearValue: 1,
          depthLoadOp: 'clear', depthStoreOp: 'store' } });
      pass.setPipeline(this.pipeline);
      pass.setBindGroup(0, plane.group);
      pass.draw(3);
      pass.end();
    }
    // Report a single transfer per source regardless of layer count.
    // The worker publishes this counter without logging every frame.
    this.copies++;
    return entry;
  }
}
