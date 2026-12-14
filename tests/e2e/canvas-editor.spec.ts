import { test, expect, type Page } from '@playwright/test';
import { gotoApp, waitForBespokeReady } from './helpers';

/** GL / WebGPU errors and the old fixed-buffer overflow ("bufferSubData: buffer overflow"). */
function collectRendererErrors(page: Page): string[] {
  const errors: string[] = [];
  page.on('console', (msg) => {
    const text = msg.text();
    if (/overflow|GL_INVALID|WebGL: |WebGPU error|Validation/i.test(text)) errors.push(text);
  });
  return errors;
}

async function canvasCentre(page: Page): Promise<{ x: number; y: number }> {
  const box = await page.locator('#canvas').boundingBox();
  if (!box) throw new Error('no canvas');
  return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
}

test.describe('Canvas editor', () => {
  test.use({ viewport: { width: 1920, height: 1080 } });

  test('a 100-module patch zoomed all the way out renders without overflow', async ({ page }) => {
    const errors = collectRendererErrors(page);
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);

    const added = await page.evaluate(() => {
      const types = ['oscillator', 'filter', 'gain', 'lfo', 'adsr', 'delay', 'reverb', 'mixer', 'noise', 'comment'];
      let count = 0;
      for (let i = 0; i < 100; i++) {
        const id = window.__bespoke?.createModule(types[i % types.length], (i % 10) * 260, Math.floor(i / 10) * 300 + 150) ?? -1;
        if (id >= 0) count++;
      }
      return count;
    });
    expect(added).toBe(100);

    // The issue's repro: 12 wheel steps out at 1920x1080.
    const centre = await canvasCentre(page);
    await page.mouse.move(centre.x, centre.y);
    for (let i = 0; i < 12; i++) {
      await page.mouse.wheel(0, 100);
      await page.waitForTimeout(30);
    }
    await page.waitForTimeout(300);

    expect(errors).toEqual([]);
    // Something other than the background got drawn across the zoomed-out patch.
    const distinctColours = await page.evaluate(() => {
      const canvas = document.querySelector<HTMLCanvasElement>('#canvas');
      if (!canvas) return 0;
      const probe = document.createElement('canvas');
      probe.width = 64;
      probe.height = 36;
      const ctx = probe.getContext('2d');
      if (!ctx) return 0;
      ctx.drawImage(canvas, 0, 0, probe.width, probe.height);
      const data = ctx.getImageData(0, 0, probe.width, probe.height).data;
      const seen = new Set<number>();
      for (let i = 0; i < data.length; i += 4) seen.add((data[i] << 16) | (data[i + 1] << 8) | data[i + 2]);
      return seen.size;
    });
    expect(distinctColours).toBeGreaterThan(20);
  });

  test('find types into the canvas and Delete removes the selection', async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
    const before = await page.evaluate(() => window.__bespoke?.getModuleCount() ?? 0);
    await page.evaluate(() => window.__bespoke?.createModule('bitcrush', 600, 400));
    expect(await page.evaluate(() => window.__bespoke?.getModuleCount() ?? 0)).toBe(before + 1);

    await page.locator('#canvas').click({ position: { x: 20, y: 300 } });
    await page.keyboard.press('Control+f');
    await page.keyboard.type('bitcr');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Delete');
    await expect.poll(() => page.evaluate(() => window.__bespoke?.getModuleCount() ?? 0)).toBe(before);

    await page.keyboard.press('Control+z');
    await expect.poll(() => page.evaluate(() => window.__bespoke?.getModuleCount() ?? 0)).toBe(before + 1);
  });
});
