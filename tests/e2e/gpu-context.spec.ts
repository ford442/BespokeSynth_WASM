import { expect, test } from '@playwright/test';
import { gotoApp, testRenderer, waitForBespokeReady } from './helpers';

test('GPU health is available after initialization', async ({ page }) => {
  await gotoApp(page);
  await waitForBespokeReady(page);
  expect(await page.evaluate(() => window.__bespoke?.getGpuHealth())).toEqual({ uncapturedErrorCount: 0 });
});

test('a zero WebGL context handle reports failure, not success', async ({ page }) => {
  await page.addInitScript(() => {
    const original = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (this: HTMLCanvasElement, ...args: Parameters<typeof original>) {
      if (args[0] === 'webgl2') return null;
      return original.apply(this, args);
    } as typeof original;
  });
  const messages: string[] = [];
  page.on('console', (message) => messages.push(message.text()));
  await page.goto('/?renderer=webgl');
  await expect.poll(() => messages.find((message) => message.includes('WebGL2 context creation failed'))).toBeTruthy();
  const failure = messages.find((message) => message.includes('WebGL2 context creation failed')) ?? '';
  expect(failure).toContain('context handle 0');
  expect(failure).not.toContain('success');
});

test('uncaptured WebGPU validation errors increment health', async ({ page }) => {
  test.skip(testRenderer() !== 'webgpu', 'requires a WebGPU-capable browser');
  await page.addInitScript(() => {
    type Device = { createBuffer(descriptor: { size: number; usage: number }): unknown };
    type Adapter = { requestDevice(...args: unknown[]): Promise<Device> };
    const gpu = (navigator as unknown as { gpu: { requestAdapter(...args: unknown[]): Promise<Adapter | null> } }).gpu;
    const requestAdapter = gpu.requestAdapter.bind(gpu);
    gpu.requestAdapter = async (...args) => {
      const adapter = await requestAdapter(...args);
      if (adapter) {
        const requestDevice = adapter.requestDevice.bind(adapter);
        adapter.requestDevice = async (...deviceArgs) => {
          const device = await requestDevice(...deviceArgs);
          (window as unknown as { testGpuDevice: Device }).testGpuDevice = device;
          return device;
        };
      }
      return adapter;
    };
  });
  await gotoApp(page);
  await waitForBespokeReady(page);
  const before = await page.evaluate(() => window.__bespoke?.getGpuHealth().uncapturedErrorCount ?? 0);
  await page.evaluate(() => {
    const device = (window as unknown as {
      testGpuDevice: { createBuffer(descriptor: { size: number; usage: number }): unknown };
    }).testGpuDevice;
    device.createBuffer({ size: 4, usage: 0 });
    // An idle canvas submits nothing; a frame flushes the queue so the error event arrives.
    window.__bespoke?.renderFrame();
  });
  await expect.poll(() => page.evaluate(() => window.__bespoke?.getGpuHealth().uncapturedErrorCount)).toBe(before + 1);
});

/** Records the features each GPUAdapter.requestDevice call asked for. */
async function recordRequestedFeatures(page: import('@playwright/test').Page): Promise<void> {
  await page.addInitScript(() => {
    type Adapter = { requestDevice(descriptor?: { requiredFeatures?: Iterable<string> }): Promise<unknown> };
    const gpu = (navigator as unknown as { gpu?: { requestAdapter(...args: unknown[]): Promise<Adapter | null> } }).gpu;
    if (!gpu) return;
    const requested: string[][] = [];
    (window as unknown as { requestedGpuFeatures: string[][] }).requestedGpuFeatures = requested;
    const requestAdapter = gpu.requestAdapter.bind(gpu);
    gpu.requestAdapter = async (...args) => {
      const adapter = await requestAdapter(...args);
      if (adapter) {
        const requestDevice = adapter.requestDevice.bind(adapter);
        adapter.requestDevice = (descriptor) => {
          requested.push([...(descriptor?.requiredFeatures ?? [])]);
          return requestDevice(descriptor);
        };
      }
      return adapter;
    };
  });
}

function requestedFeatures(page: import('@playwright/test').Page): Promise<string[][]> {
  return page.evaluate(() => (window as unknown as { requestedGpuFeatures?: string[][] }).requestedGpuFeatures ?? []);
}

test('without ?gpuProfile=1 no device feature is requested and timings are off', async ({ page }) => {
  test.skip(testRenderer() !== 'webgpu', 'requires a WebGPU-capable browser');
  await recordRequestedFeatures(page);
  await gotoApp(page, 'renderTest=1&recover=0');
  await waitForBespokeReady(page);
  expect(await requestedFeatures(page)).toEqual([[]]);
  const timings = await page.evaluate(() => window.__bespoke?.getGpuPassTimings());
  expect(timings?.state).toBe('off');
  await expect(page.locator('#gpuProfileHud')).toHaveCount(0);
});

test('?gpuProfile=1 times the main 2D pass and the analyzer FFT on the GPU', async ({ page }) => {
  test.skip(testRenderer() !== 'webgpu', 'requires a WebGPU-capable browser');
  await recordRequestedFeatures(page);
  await gotoApp(page, 'renderTest=1&recover=0&gpuProfile=1');
  await waitForBespokeReady(page);
  expect(await requestedFeatures(page)).toEqual([['timestamp-query']]);
  // Dock the live analyzer (title bar "Analyzer" button) so frames also run the FFT compute pass.
  await page.locator('#canvas').click({ position: { x: 300, y: 20 } });

  // Readbacks resolve a few frames late; draw until both passes have been timed.
  await expect
    .poll(
      async () => {
        const timings = await page.evaluate(() => {
          window.__bespoke?.renderFrame();
          return window.__bespoke?.getGpuPassTimings();
        });
        return timings ? Math.min(timings.main2d.samples, timings.analyzerFft.samples) : 0;
      },
      { timeout: 15000 },
    )
    .toBeGreaterThan(2);
  const timings = await page.evaluate(() => window.__bespoke?.getGpuPassTimings());
  expect(timings?.state).toBe('active');
  for (const pass of [timings?.main2d, timings?.analyzerFft]) {
    expect(pass?.avgMs).toBeGreaterThanOrEqual(0);
    expect(pass?.maxMs).toBeGreaterThanOrEqual(pass?.lastMs ?? 0);
    expect(pass?.maxMs).toBeLessThan(1000);
  }
  await expect(page.locator('#gpuProfileHud')).toContainText('2d:');
  expect(await page.evaluate(() => window.__bespoke?.getGpuHealth().uncapturedErrorCount)).toBe(0);
});

test('?gpuProfile=1 on WebGL2 reports unsupported', async ({ page }) => {
  test.skip(testRenderer() !== 'webgl', 'the WebGL2 projects');
  await gotoApp(page, 'recover=0&gpuProfile=1');
  await waitForBespokeReady(page);
  expect((await page.evaluate(() => window.__bespoke?.getGpuPassTimings()))?.state).toBe('unsupported');
  await expect(page.locator('#gpuProfileHud')).toContainText('no timestamp-query');
});
