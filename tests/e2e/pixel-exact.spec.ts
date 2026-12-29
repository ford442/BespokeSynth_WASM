/**
 * Pixel-exact canvas (#170): the backing store equals the canvas's box in physical pixels at any
 * zoom, clip rects clip on both backends, and the optional start-up paths (a compatibility adapter,
 * wide colour) draw.
 */
import { expect, test, type Page } from '@playwright/test';
import { gotoApp, testRenderer, waitForBespokeReady } from './helpers';
import { comparePngs, pixelAt } from './pixelDiff';

async function frame(page: Page): Promise<Buffer> {
  const dataUrl = await page.evaluate(() => {
    window.__bespoke?.renderFrame();
    return (document.getElementById('canvas') as HTMLCanvasElement).toDataURL('image/png');
  });
  return Buffer.from(dataUrl.slice(dataUrl.indexOf(',') + 1), 'base64');
}

/**
 * The canvas box as this browser snaps it, or null where it does not say, or says something that is
 * not this layout's box (the app ignores it then too: `deviceBoxAgrees`). Under an emulated
 * `deviceScaleFactor` Chromium and Firefox both report CSS pixels, so above 100 % the check here is
 * CSS size times ratio.
 */
function deviceBox(page: Page): Promise<[number, number] | null> {
  return page.evaluate(
    () =>
      new Promise<[number, number] | null>((resolve) => {
        const canvas = document.getElementById('canvas') as HTMLCanvasElement;
        const observer = new ResizeObserver((entries) => {
          observer.disconnect();
          const boxes = entries[0].devicePixelContentBoxSize as readonly ResizeObserverSize[] | undefined;
          if (!boxes?.length) return resolve(null);
          const { width, height } = entries[0].contentRect;
          const agrees =
            Math.abs(boxes[0].inlineSize - width * window.devicePixelRatio) <= 1 &&
            Math.abs(boxes[0].blockSize - height * window.devicePixelRatio) <= 1;
          resolve(agrees ? [boxes[0].inlineSize, boxes[0].blockSize] : null);
        });
        try {
          observer.observe(canvas, { box: 'device-pixel-content-box' });
        } catch {
          resolve(null);
        }
      }),
  );
}

const backing = (page: Page) =>
  page.evaluate(() => {
    const canvas = document.getElementById('canvas') as HTMLCanvasElement;
    return [canvas.width, canvas.height] as [number, number];
  });

for (const scale of [1, 1.1, 1.25, 1.5, 1.75, 2]) {
  test.describe(`at ${scale * 100} %`, () => {
    test.use({ deviceScaleFactor: scale, viewport: { width: 1163, height: 701 } });

    test('the backing store is the canvas box in physical pixels', async ({ page }) => {
      await gotoApp(page, 'recover=0');
      await waitForBespokeReady(page);
      for (const viewport of [
        { width: 1163, height: 701 },
        { width: 1007, height: 653 },
      ]) {
        await page.setViewportSize(viewport);
        const box = await deviceBox(page);
        if (box) {
          await expect.poll(() => backing(page)).toEqual(box);
        } else {
          const css = await page.locator('#canvas').boundingBox();
          for (const [side, size] of [css?.width ?? 0, css?.height ?? 0].entries()) {
            await expect.poll(async () => Math.abs((await backing(page))[side] - size * scale)).toBeLessThanOrEqual(1);
          }
        }
        // C++ got the same numbers, and a frame does not resize the canvas behind the host's back.
        const size = await page.evaluate(() => {
          window.__bespoke?.renderFrame();
          return window.__bespoke?.getCanvasSize();
        });
        expect([size?.pixelWidth, size?.pixelHeight]).toEqual(await backing(page));
        expect(size?.pixelRatio).toBeCloseTo(scale, 5);
      }
      expect((await page.evaluate(() => window.__bespoke?.getGpuHealth()))?.uncapturedErrorCount).toBe(0);
    });
  });
}

test('an unchanged size does not touch the canvas', async ({ page }) => {
  await gotoApp(page, 'recover=0');
  await waitForBespokeReady(page);
  const writes = await page.evaluate(async () => {
    const canvas = document.getElementById('canvas') as HTMLCanvasElement;
    const native = Object.getOwnPropertyDescriptor(HTMLCanvasElement.prototype, 'width');
    let count = 0;
    Object.defineProperty(canvas, 'width', {
      configurable: true,
      get: () => native?.get?.call(canvas) as number,
      set: (value: number) => {
        count++;
        native?.set?.call(canvas, value);
      },
    });
    window.dispatchEvent(new Event('resize'));
    await new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    return count;
  });
  expect(writes).toBe(0);
});

test.describe('render scale', () => {
  // Desktop Safari's ratio is 2, where picking "2×" would change nothing.
  test.use({ deviceScaleFactor: 1 });

  test('the render scale picker applies at once and is remembered', async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
    const [width] = await backing(page);
    await page.locator('#settingsBtn').click();
    await page.locator('#advancedSettings summary').click();
    await page.locator('#renderScaleSelect').selectOption('2');
    expect((await backing(page))[0]).toBe(width * 2);
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
    await page.locator('#settingsBtn').click();
    await page.locator('#advancedSettings summary').click();
    await expect(page.locator('#renderScaleSelect')).toHaveValue('2');
    expect((await backing(page))[0]).toBe(width * 2);
    await gotoApp(page, 'recover=0&scale=1');
    await waitForBespokeReady(page);
    expect((await backing(page))[0]).toBe(width);
  });
});

for (const scale of [1, 1.5]) {
  test.describe(`clip rects at ${scale * 100} %`, () => {
    test.use({ deviceScaleFactor: scale, viewport: { width: 1280, height: 720 } });

    test('a scissor clips to its rect and is lifted again', async ({ page }) => {
      await gotoApp(page, 'renderTest=3&recover=0');
      await waitForBespokeReady(page);
      // Playwright's Firefox applies an emulated ratio only on a viewport change; until then the
      // canvas is at 1x and the sample points below would miss.
      await page.setViewportSize({ width: 1280, height: 720 });
      await expect.poll(async () => (await backing(page))[0]).toBe(1280 * scale);
      const png = await frame(page);
      const at = (x: number, y: number) => pixelAt(page, png, Math.floor(x * scale), Math.floor(y * scale));
      const blue = [0, 0, 255, 255];
      const red = [255, 0, 0, 255];
      // drawPrimitivesTestScene: blue 20..120 x 20..80, red clipped to 40..90 x 30..50.
      expect(await at(30, 40), 'left of the clip').toEqual(blue);
      expect(await at(100, 40), 'right of the clip').toEqual(blue);
      expect(await at(50, 25), 'above the clip').toEqual(blue);
      expect(await at(50, 60), 'below the clip').toEqual(blue);
      expect(await at(42, 32), 'inside, top left').toEqual(red);
      expect(await at(87, 48), 'inside, bottom right').toEqual(red);
      expect(await at(65, 42), 'the nested clip').toEqual([255, 255, 255, 255]);
      expect(await at(65, 47), 'below the nested clip').toEqual(red);
      expect(await at(145, 25), 'after resetScissor').toEqual([0, 255, 0, 255]);
      expect(await at(235, 75), 'after resetScissor').toEqual([0, 255, 0, 255]);
    });
  });
}

test.describe('WebGPU start-up', () => {
  test.beforeEach(() => {
    test.skip(testRenderer() !== 'webgpu', 'requires a WebGPU-capable browser');
  });

  /** Only a compatibility adapter; `storageBuffers` is how many it allows vertex and fragment shaders. */
  async function onlyCompatibility(page: Page, storageBuffers: number | null = null): Promise<void> {
    await page.addInitScript((allowed) => {
      type Options = { featureLevel?: string } | undefined;
      const { gpu } = navigator as unknown as { gpu: { requestAdapter(options?: Options): Promise<unknown> } };
      const requestAdapter = gpu.requestAdapter.bind(gpu);
      const levels: string[] = [];
      (window as unknown as { requestedLevels: string[] }).requestedLevels = levels;
      gpu.requestAdapter = (options) => {
        levels.push(options?.featureLevel ?? 'core');
        return options?.featureLevel === 'compatibility' ? requestAdapter(options) : Promise.resolve(null);
      };
      if (allowed === null) return;
      const limits = (window as unknown as { GPUSupportedLimits: { prototype: object } }).GPUSupportedLimits.prototype;
      for (const stage of ['Vertex', 'Fragment']) {
        Object.defineProperty(limits, `maxStorageBuffersIn${stage}Stage`, { get: () => allowed });
      }
    }, storageBuffers);
  }

  test('without a core adapter a compatibility one is requested before giving up', async ({ page }) => {
    await onlyCompatibility(page);
    await gotoApp(page, 'renderTest=1&recover=0');
    await waitForBespokeReady(page);
    const levels = await page.evaluate(() => (window as unknown as { requestedLevels: string[] }).requestedLevels);
    expect(levels[0]).toBe('core');
    expect(levels.at(-1)).toBe('compatibility');
    expect(await page.evaluate(() => window.__bespoke?.getRendererBackend())).toBe('webgpu');
    expect((await page.evaluate(() => window.__bespoke?.getRenderStats()))?.compatibilityAdapter).toBe(true);
    // The live analyzer (title bar button) falls back to the CPU FFT there.
    await page.locator('#canvas').click({ position: { x: 300, y: 20 } });
    expect(await pixelAt(page, await frame(page), 600, 20)).toEqual([26, 26, 31, 255]);
    expect((await page.evaluate(() => window.__bespoke?.getGpuHealth()))?.uncapturedErrorCount).toBe(0);
  });

  test('a device without storage buffers in vertex shaders draws the same picture', async ({ browser, page }) => {
    const shot = async (target: Page) => {
      await gotoApp(target, 'renderTest=2&recover=0');
      await waitForBespokeReady(target);
      expect(await target.evaluate(() => window.__bespoke?.getRendererBackend())).toBe('webgpu');
      expect((await target.evaluate(() => window.__bespoke?.getGpuHealth()))?.uncapturedErrorCount).toBe(0);
      return frame(target);
    };
    const usual = await browser.newPage();
    try {
      const expected = await shot(usual);
      await onlyCompatibility(page, 0);
      const diff = await comparePngs(page, await shot(page), expected, { channelThreshold: 2 });
      expect(diff.actualSize).toEqual(diff.expectedSize);
      expect(diff.differingPixels, `largest difference ${diff.maxChannelDiff}`).toBe(0);
    } finally {
      await usual.close();
    }
  });

  for (const mode of ['p3', 'hdr'] as const) {
    test(`?color=${mode} draws, and screenshots stay sRGB`, async ({ page }) => {
      await gotoApp(page, 'renderTest=1&recover=0');
      await waitForBespokeReady(page);
      expect(await page.evaluate(() => window.__bespoke?.getColorMode())).toBe('srgb');
      const shot = () =>
        page.evaluate(async () => window.__bespoke?.captureScreenshot({ x: 0, y: 0, width: 700, height: 60 }));
      const decode = (url: string | null | undefined) => Buffer.from((url ?? '').split(',')[1] ?? '', 'base64');
      const srgb = await pixelAt(page, decode(await shot()), 600, 20);

      await gotoApp(page, `renderTest=1&recover=0&color=${mode}`);
      await waitForBespokeReady(page);
      expect(await page.evaluate(() => window.__bespoke?.getColorMode())).toBe(mode);
      const wide = await pixelAt(page, decode(await shot()), 600, 20);
      for (let channel = 0; channel < 4; channel++) {
        expect(Math.abs(wide[channel] - srgb[channel]), `${wide.join()} vs ${srgb.join()}`).toBeLessThanOrEqual(2);
      }
      expect((await page.evaluate(() => window.__bespoke?.getGpuHealth()))?.uncapturedErrorCount).toBe(0);
    });
  }
});
