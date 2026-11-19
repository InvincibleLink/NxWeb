// R0 spike: render a triangle with WebGPU and read back the pixels.
// The vertex data is fixed here; the real backend will be driven from the wasm NVN layer.
const WGSL = /* wgsl */ `
struct VOut {
  @builtin(position) pos: vec4f,
  @location(0) color: vec3f,
};
@vertex
fn vs(@builtin(vertex_index) i: u32) -> VOut {
  var p = array<vec2f, 3>(vec2f(0.0, -0.8), vec2f(0.8, 0.6), vec2f(-0.8, 0.6));
  var c = array<vec3f, 3>(vec3f(1.0, 0.15, 0.15), vec3f(0.15, 1.0, 0.3), vec3f(0.2, 0.4, 1.0));
  return VOut(vec4f(p[i], 0.0, 1.0), c[i]);
}
@fragment
fn fs(in: VOut) -> @location(0) vec4f {
  return vec4f(in.color, 1.0);
}
`;

const CLEAR = { r: 0.02, g: 0.02, b: 0.05, a: 1.0 };

export async function runGpuSpike(canvas) {
  const out = { ok: false, error: null, adapter: null, non_clear_pixels: 0, avg: 0, format: null };
  if (!('gpu' in navigator)) { out.error = 'navigator.gpu is missing'; return out; }
  let adapter;
  try {
    adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' });
  } catch (e) { out.error = 'requestAdapter threw: ' + e.message; return out; }
  if (!adapter) { out.error = 'requestAdapter returned null (no WebGPU adapter)'; return out; }
  out.adapter = adapter.info?.description || adapter.info?.vendor || 'adapter';

  let device;
  try {
    device = await adapter.requestDevice();
  } catch (e) { out.error = 'requestDevice threw: ' + e.message; return out; }

  const gpuErrors = [];
  device.addEventListener('uncapturederror', (ev) => gpuErrors.push(String(ev.error?.message || ev.error)));

  const width = canvas.width, height = canvas.height;
  const format = navigator.gpu.getPreferredCanvasFormat();
  out.format = format;
  const context = canvas.getContext('webgpu');
  context.configure({
    device,
    format,
    alphaMode: 'opaque',
    usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC,
  });

  const module = device.createShaderModule({ code: WGSL });
  const pipeline = device.createRenderPipeline({
    layout: 'auto',
    vertex: { module, entryPoint: 'vs' },
    fragment: { module, entryPoint: 'fs', targets: [{ format }] },
    primitive: { topology: 'triangle-list' },
  });

  const texture = context.getCurrentTexture();
  const bytesPerRow = Math.ceil((width * 4) / 256) * 256;
  const readback = device.createBuffer({
    size: bytesPerRow * height,
    usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ,
  });

  const encoder = device.createCommandEncoder();
  const pass = encoder.beginRenderPass({
    colorAttachments: [{
      view: texture.createView(),
      clearValue: CLEAR,
      loadOp: 'clear',
      storeOp: 'store',
    }],
  });
  pass.setPipeline(pipeline);
  pass.draw(3);
  pass.end();
  encoder.copyTextureToBuffer(
    { texture },
    { buffer: readback, bytesPerRow, rowsPerImage: height },
    { width, height, depthOrArrayLayers: 1 },
  );
  device.queue.submit([encoder.finish()]);
  await device.queue.onSubmittedWorkDone();

  try {
    await readback.mapAsync(GPUMapMode.READ);
    const src = new Uint8Array(readback.getMappedRange());
    let lit = 0;
    let sum = 0;
    for (let y = 0; y < height; y++) {
      const row = y * bytesPerRow;
      for (let x = 0; x < width; x++) {
        const o = row + x * 4;
        const b = src[o], g = src[o + 1], r = src[o + 2];
        if (r > 60 || g > 60 || b > 60) lit++;
        sum += r + g + b;
      }
    }
    out.non_clear_pixels = lit;
    out.avg = Math.round(sum / (width * height * 3));
    out.ok = lit > 1000;
    if (!out.ok) out.error = `only ${lit} lit pixels`;
    if (gpuErrors.length) { out.ok = false; out.error = gpuErrors.join(' | '); }
  } catch (e) {
    out.error = 'readback failed: ' + e.message;
  } finally {
    readback.unmap?.();
    readback.destroy();
    device.destroy();
  }
  return out;
}
