import { test, expect } from '@playwright/test';
import { gotoApp, waitForBespokeReady } from './helpers';

test.describe('Host layer single path', () => {
  test('one pointerdown produces exactly one WASM pointer-down call', async ({ page }) => {
    await gotoApp(page);
    await waitForBespokeReady(page);

    const counts = await page.evaluate(async () => {
      window.__bespoke?.resetHostCounters();

      const canvas = document.getElementById('canvas');
      if (!canvas) throw new Error('canvas missing');

      const rect = canvas.getBoundingClientRect();
      // Mouse input arrives as Pointer Events (mouse/touch/pen share one path).
      canvas.dispatchEvent(
        new PointerEvent('pointerdown', {
          bubbles: true,
          pointerId: 1,
          pointerType: 'mouse',
          isPrimary: true,
          clientX: rect.left + 40,
          clientY: rect.top + 40,
          button: 0,
        }),
      );
      canvas.dispatchEvent(
        new PointerEvent('pointerup', {
          bubbles: true,
          pointerId: 1,
          pointerType: 'mouse',
          isPrimary: true,
          clientX: rect.left + 40,
          clientY: rect.top + 40,
          button: 0,
        }),
      );

      await new Promise((resolve) => requestAnimationFrame(resolve));

      return {
        mouseDown: window.__bespoke?.getHostMouseDownCount() ?? -1,
      };
    });

    expect(counts.mouseDown).toBe(1);
  });

  test('an idle patch draws nothing while host frames keep ticking', async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);

    const counts = await page.evaluate(async () => {
      const api = window.__bespoke;
      // Let the first frames and any tooltip dwell settle, then count a quiet window.
      await new Promise((resolve) => setTimeout(resolve, 600));
      api?.resetHostCounters();
      const startHost = api?.getHostFrameCount() ?? 0;
      await new Promise((resolve) => setTimeout(resolve, 1000));
      return {
        wasmDelta: api?.getHostRenderCount() ?? 0,
        hostDelta: (api?.getHostFrameCount() ?? 0) - startHost,
        skipped: api?.getHostRenderSkipCount() ?? 0,
      };
    });

    expect(counts.hostDelta).toBeGreaterThanOrEqual(5);
    expect(counts.wasmDelta).toBeLessThanOrEqual(1);
    expect(counts.skipped).toBeGreaterThanOrEqual(counts.hostDelta - 2);
  });

  test('input marks the canvas dirty so frames follow pointer moves', async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);

    const box = await page.locator('#canvas').boundingBox();
    if (!box) throw new Error('canvas has no box');
    await page.evaluate(() => new Promise((resolve) => setTimeout(resolve, 600)));
    await page.evaluate(() => window.__bespoke?.resetHostCounters());

    for (let i = 0; i < 10; i++) {
      await page.mouse.move(box.x + 100 + i * 7, box.y + 120 + i * 5);
      await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => resolve(null))));
    }

    const drawn = await page.evaluate(() => window.__bespoke?.getHostRenderCount() ?? 0);
    expect(drawn).toBeGreaterThanOrEqual(3);
  });

  test('keydown and keyup use the same key identity', async ({ page }) => {
    await gotoApp(page);
    await waitForBespokeReady(page);

    const letter = await page.evaluate(async () => {
      const canvas = document.getElementById('canvas');
      if (!canvas) throw new Error('canvas missing');
      canvas.focus();
      document.dispatchEvent(new KeyboardEvent('keydown', { key: 'a', code: 'KeyA', bubbles: true }));
      document.dispatchEvent(new KeyboardEvent('keyup', { key: 'a', code: 'KeyA', bubbles: true }));
      return window.__bespoke?.getLastKeyCodes();
    });
    expect(letter?.down).toBe(65);
    expect(letter?.up).toBe(65);
    expect(letter?.down).toBe(letter?.up);

    const shift = await page.evaluate(async () => {
      document.dispatchEvent(
        new KeyboardEvent('keydown', { key: 'Shift', code: 'ShiftLeft', bubbles: true, shiftKey: true }),
      );
      document.dispatchEvent(
        new KeyboardEvent('keyup', { key: 'Shift', code: 'ShiftLeft', bubbles: true }),
      );
      return window.__bespoke?.getLastKeyCodes();
    });
    expect(shift?.down).toBe(16);
    expect(shift?.up).toBe(16);
  });
});

test('the UI module is preloaded, and each of its files is downloaded once', async ({ page }) => {
  // A preload whose address or mode differs from the request it is for shows up as a second one.
  const requests: string[] = [];
  page.on('request', (request) => requests.push(request.url()));
  await gotoApp(page, 'recover=0');
  const preloads = await page
    .locator('link[rel="preload"]')
    .evaluateAll((links) => links.map((link) => (link as HTMLLinkElement).href));
  await waitForBespokeReady(page);

  expect(preloads.map((url) => new URL(url).pathname.split('/').pop())).toEqual([
    'BespokeSynthWASM.js',
    'BespokeSynthWASM.wasm',
    'BespokeSynthWASM.data',
  ]);
  const ours = requests.filter((url) => /BespokeSynthWASM\.(js|wasm|data)/.test(url));
  expect(ours.sort()).toEqual(preloads.sort());
});
