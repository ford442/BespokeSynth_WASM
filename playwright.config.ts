import { defineConfig, devices } from '@playwright/test';

// Renderer specs: the subset the non-default browsers and backends run.
const GPU_SPECS = ['basic.spec.ts', 'gpu-context.spec.ts', 'render-baselines.spec.ts', 'pixel-exact.spec.ts'];
// Firefox and WebKit run the WebGL2 path only; the audio specs depend on Chromium's
// AudioWorklet/SharedArrayBuffer behaviour and its fake media devices.
const WEBGL_BROWSER_SPECS = [...GPU_SPECS, 'text-rendering.spec.ts'];

export default defineConfig({
  testDir: './tests/e2e',
  fullyParallel: true,
  forbidOnly: !!process.env.CI,
  retries: process.env.CI ? 2 : 0,
  workers: process.env.CI ? 1 : undefined,
  reporter: 'html',
  use: {
    baseURL: process.env.PLAYWRIGHT_BASE_URL ?? 'http://localhost:9876',
    trace: 'on-first-retry',
    screenshot: 'only-on-failure',
  },

  projects: [
    {
      // WebGL2 through ANGLE on SwiftShader GL. Runs every spec.
      name: 'chromium',
      metadata: { renderer: 'webgl' },
      use: {
        ...devices['Desktop Chrome'],
        launchOptions: {
          args: [
            '--use-gl=angle',
            '--use-angle=swiftshader-webgl',
            // Fake capture device + auto-accepted prompt: getUserMedia works headless (mic-capture.spec.ts).
            '--use-fake-device-for-media-stream',
            '--use-fake-ui-for-media-stream',
          ],
        },
      },
    },
    {
      // WebGPU (Dawn) on SwiftShader Vulkan, the default backend. ANGLE must run on Vulkan too:
      // with ANGLE on SwiftShader GL the compositor cannot import the WebGPU swap chain
      // ("Could not find SharedImageBackingFactory ... WebgpuSwapChainTexture") and the device
      // is destroyed on the first present. WebGL2 pages in this project use ANGLE on Vulkan.
      name: 'chromium-webgpu',
      metadata: { renderer: 'webgpu' },
      testMatch: [...GPU_SPECS, 'runtime-safety.spec.ts', 'live-cables-perf.spec.ts'],
      use: {
        ...devices['Desktop Chrome'],
        launchOptions: {
          args: [
            '--enable-unsafe-webgpu',
            '--use-webgpu-adapter=swiftshader',
            '--enable-features=Vulkan',
            '--use-vulkan=swiftshader',
            '--use-angle=vulkan',
          ],
        },
      },
    },
    {
      // The WebGL2 path on Gecko (Firefox has no WebGPU on Linux) over Mesa llvmpipe. Headless
      // Firefox finds no GL driver ("Exhausted GL driver options"), so CI runs this project
      // headed under Xvfb: `xvfb-run -a npm run test:e2e -- --project=firefox --headed`.
      name: 'firefox',
      metadata: { renderer: 'webgl' },
      testMatch: WEBGL_BROWSER_SPECS,
      use: {
        ...devices['Desktop Firefox'],
        launchOptions: {
          firefoxUserPrefs: {
            // No GPU in CI; allow WebGL on the software rasterizer.
            'webgl.force-enabled': true,
          },
        },
      },
    },
    {
      // The WebGL2 path on WebKitGTK (no WebGPU in Playwright's WebKit). Runs headless.
      name: 'webkit',
      metadata: { renderer: 'webgl' },
      testMatch: WEBGL_BROWSER_SPECS,
      use: { ...devices['Desktop Safari'] },
    },
  ],

  webServer: process.env.PLAYWRIGHT_SKIP_WEBSERVER
    ? undefined
    : {
        command: 'node scripts/e2e-static-server.js 9876',
        url: process.env.PLAYWRIGHT_BASE_URL ?? 'http://localhost:9876',
        reuseExistingServer: true,
      },
});
