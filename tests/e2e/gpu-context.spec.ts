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
  });
  await expect.poll(() => page.evaluate(() => window.__bespoke?.getGpuHealth().uncapturedErrorCount)).toBe(before + 1);
});
