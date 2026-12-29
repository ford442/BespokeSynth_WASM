import { expect, test, type Page } from '@playwright/test';
import { gotoApp, testRenderer, waitForBespokeReady } from './helpers';

/**
 * What one frame costs the GPU API: draw calls, and bytes uploaded. The counts are the same on a
 * software renderer as on a real GPU, so CI can hold them; frame time it cannot (see gpu-testing.md).
 */
const MAX_DRAW_CALLS = 60;
const MAX_UPLOAD_BYTES = 300 * 1024;

interface FrameCost {
  draws: number;
  bytes: number;
}

/** Counts every draw and upload the page makes through WebGL2 or WebGPU. */
async function countGpuCalls(page: Page): Promise<void> {
  await page.addInitScript(() => {
    const cost = { draws: 0, bytes: 0 };
    (window as unknown as { __frameCost: FrameCost }).__frameCost = cost;

    type Method = (this: unknown, ...args: unknown[]) => unknown;
    const spy = (type: string, method: string, note: (args: unknown[]) => void) => {
      const prototype = (globalThis as unknown as Record<string, { prototype: Record<string, Method> } | undefined>)[type]
        ?.prototype;
      if (!prototype || typeof prototype[method] !== 'function') return;
      const original = prototype[method];
      prototype[method] = function (...args) {
        note(args);
        return original.apply(this, args);
      };
    };
    const countDraw = () => void (cost.draws += 1);
    /** `offset` and `length` count elements of `data`; without a length it is the rest of it. */
    const countBytes = (data: unknown, offset: unknown, length: unknown) => {
      if (typeof data !== 'object' || data === null) return; // bufferData(size): storage, nothing sent
      const { byteLength, BYTES_PER_ELEMENT = 1 } = data as { byteLength: number; BYTES_PER_ELEMENT?: number };
      const start = (typeof offset === 'number' ? offset : 0) * BYTES_PER_ELEMENT;
      cost.bytes += typeof length === 'number' && length > 0 ? length * BYTES_PER_ELEMENT : byteLength - start;
    };

    for (const draw of ['drawArrays', 'drawElements', 'drawArraysInstanced', 'drawElementsInstanced']) {
      spy('WebGL2RenderingContext', draw, countDraw);
    }
    spy('WebGL2RenderingContext', 'bufferData', (args) => countBytes(args[1], args[3], args[4]));
    spy('WebGL2RenderingContext', 'bufferSubData', (args) => countBytes(args[2], args[3], args[4]));
    for (const draw of ['draw', 'drawIndexed', 'drawIndirect', 'drawIndexedIndirect']) {
      spy('GPURenderPassEncoder', draw, countDraw);
    }
    spy('GPUQueue', 'writeBuffer', (args) => countBytes(args[2], args[3], args[4]));
  });
}

/** One frame, drawn now. */
function measureFrame(page: Page): Promise<FrameCost> {
  return page.evaluate(() => {
    const cost = (window as unknown as { __frameCost: FrameCost }).__frameCost;
    cost.draws = 0;
    cost.bytes = 0;
    window.__bespoke!.renderFrame();
    return { ...cost };
  });
}

test('the largest demo patch draws within its budget, stopped and playing', async ({ page }, testInfo) => {
  test.setTimeout(120_000);
  await countGpuCalls(page);
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  expect(await page.evaluate(() => window.__bespoke!.loadBundledLayout('/resource/demos/live-set.json'))).toBe(true);
  expect(await page.evaluate(() => window.__bespoke!.getModules().length)).toBeGreaterThan(20);

  const frames: Record<string, FrameCost> = { stopped: await measureFrame(page) };
  await page.locator('#playBtn').click();
  // The transport runs once a cable shows its signal, whether or not this machine has a sound device.
  await expect
    .poll(() => page.evaluate(() => window.__bespoke!.getModules().some((m) => window.__bespoke!.getCableSignal(m.id) !== 'plain')))
    .toBe(true);
  // Live cables and the meters: the busiest of a second of frames.
  frames.playing = { draws: 0, bytes: 0 };
  for (let i = 0; i < 20; i += 1) {
    const { draws, bytes } = await measureFrame(page);
    frames.playing = { draws: Math.max(frames.playing.draws, draws), bytes: Math.max(frames.playing.bytes, bytes) };
    await page.waitForTimeout(50);
  }

  await testInfo.attach('frame-cost.json', { body: JSON.stringify(frames), contentType: 'application/json' });
  for (const [state, { draws, bytes }] of Object.entries(frames)) {
    const where = `live-set, ${state}, ${testRenderer()}`;
    expect(draws, `${where}: the frame was counted`).toBeGreaterThan(0);
    expect(bytes, `${where}: the uploads were counted`).toBeGreaterThan(10_000);
    expect(draws, `${where}: draw calls`).toBeLessThan(MAX_DRAW_CALLS);
    expect(bytes, `${where}: bytes uploaded`).toBeLessThan(MAX_UPLOAD_BYTES);
  }
});
