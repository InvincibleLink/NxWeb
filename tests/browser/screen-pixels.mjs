// Measure the actual PNG saved by Playwright, after the window crop and
// browser presentation. Texture probes can precede the last frame by seconds.
export async function screenPixels(page, png) {
  return page.evaluate(async base64 => {
    const image = new Image();
    image.src = 'data:image/png;base64,' + base64;
    await image.decode();
    // The player adds a one-pixel border and six-pixel rounded corners.
    // Neither the border nor the surrounding page counts as scene content.
    const inset = 8;
    const width = image.width - 2 * inset, height = image.height - 2 * inset;
    if (width <= 0 || height <= 0) return { nonBlack: 0, max: 0 };
    const ctx = new OffscreenCanvas(width, height).getContext('2d');
    ctx.drawImage(image, -inset, -inset);
    const { data } = ctx.getImageData(0, 0, width, height);
    // Match the RGB sum used by the GPU readback, ignoring the alpha
    // channel. A positive result alone does not identify a game scene.
    let nonBlack = 0, max = 0;
    for (let i = 0; i < data.length; i += 4) {
      const sum = data[i] + data[i + 1] + data[i + 2];
      if (sum) nonBlack++;
      max = Math.max(max, sum);
    }
    return { nonBlack, max };
  }, png.toString('base64'));
}
