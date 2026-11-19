import { defineConfig } from '@playwright/test';

const PORT = process.env.PORT || 8080;

export default defineConfig({
  testDir: './tests/browser',
  timeout: 180_000,
  expect: { timeout: 30_000 },
  fullyParallel: false,
  workers: 1,
  reporter: [['list']],
  use: {
    baseURL: `http://127.0.0.1:${PORT}`,
    channel: 'chrome',
    headless: true,
    launchOptions: {
      args: [
        '--enable-unsafe-webgpu',
        '--enable-features=SharedArrayBuffer',
        '--use-angle=metal',
        '--disable-gpu-sandbox',
        '--no-sandbox',
      ],
    },
    screenshot: 'only-on-failure',
  },
  webServer: {
    command: 'node tools/serve.mjs',
    url: `http://127.0.0.1:${PORT}/health`,
    reuseExistingServer: true,
    timeout: 30_000,
  },
});
