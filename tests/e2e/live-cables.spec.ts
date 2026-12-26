/**
 * Live cables: while the transport plays, each cable draws what its source puts out. Checked on
 * the default patch (oscillator -> filter -> gain -> output, an LFO on the filter) through the
 * canvas's own account of how it drew each cable, on a main-thread backend and on the worklet
 * engine, whose taps cross a SharedArrayBuffer.
 */
import { expect, test, type Page } from '@playwright/test';
import { AUDIO_BACKENDS, gotoApp, openSettings, waitForBespokeReady } from './helpers';

async function moduleId(page: Page, type: string): Promise<number> {
  const id = await page.evaluate((wanted) => window.__bespoke!.getModules().find((m) => m.type === wanted)?.id, type);
  if (id === undefined) throw new Error(`the patch has no ${type}`);
  return id;
}

async function cableSignal(page: Page, id: number): Promise<string> {
  return page.evaluate((source) => window.__bespoke!.getCableSignal(source), id);
}

for (const backend of AUDIO_BACKENDS) {
  test.describe(`live cables (${backend})`, () => {
    test('muting the source dims its cable, and Stop draws plain cables again', async ({ page }) => {
      await gotoApp(page, `audio=${backend}&recover=0`);
      await waitForBespokeReady(page);
      const osc = await moduleId(page, 'oscillator');
      const gain = await moduleId(page, 'gain');
      const lfo = await moduleId(page, 'lfo');

      // Stopped: plain cables, nothing watched, and no frames asked for.
      expect(await cableSignal(page, osc)).toBe('plain');
      await page.evaluate(() => new Promise((resolve) => setTimeout(resolve, 400)));
      const idle = await page.evaluate(async () => {
        const api = window.__bespoke!;
        api.resetHostCounters();
        await new Promise((resolve) => setTimeout(resolve, 1000));
        return api.getHostRenderCount();
      });
      expect(idle, 'a stopped patch draws at most one frame a second').toBeLessThanOrEqual(1);

      await page.locator('#playBtn').click();
      await expect.poll(() => cableSignal(page, osc), { timeout: 10_000 }).toBe('active');
      await expect.poll(() => cableSignal(page, gain)).toBe('active');
      expect(await cableSignal(page, lfo)).toBe('active');

      // Muting the gain silences what it sends on: its cable goes thin and dim, its input stays lit.
      await page.evaluate((id) => window.__bespoke!.setControlValue(id, 'gain', 0), gain);
      await expect.poll(() => cableSignal(page, gain), { timeout: 10_000 }).toBe('silent');
      expect(await cableSignal(page, osc)).toBe('active');
      await page.evaluate((id) => window.__bespoke!.setControlValue(id, 'gain', 0.7), gain);
      await expect.poll(() => cableSignal(page, gain), { timeout: 10_000 }).toBe('active');

      await page.locator('#stopBtn').click();
      await expect.poll(() => cableSignal(page, osc)).toBe('plain');
      expect(await cableSignal(page, gain)).toBe('plain');
    });
  });
}

test.describe('live cables: settings', () => {
  test('Cable activity Off draws plain cables while playing, and is remembered', async ({ page }) => {
    await gotoApp(page, 'audio=sdl&recover=0');
    await waitForBespokeReady(page);
    const osc = await moduleId(page, 'oscillator');
    expect(await page.evaluate(() => window.__bespoke!.getCableActivity())).toBe(2);

    await page.locator('#playBtn').click();
    await expect.poll(() => cableSignal(page, osc), { timeout: 10_000 }).toBe('active');

    await openSettings(page);
    await page.locator('#cableActivitySelect').selectOption('off');
    await expect.poll(() => cableSignal(page, osc)).toBe('plain');
    expect(await page.evaluate(() => window.__bespoke!.getCableActivity())).toBe(0);

    await page.locator('#cableActivitySelect').selectOption('subtle');
    await expect.poll(() => cableSignal(page, osc), { timeout: 10_000 }).toBe('active');

    await page.reload();
    await waitForBespokeReady(page);
    expect(await page.evaluate(() => window.__bespoke!.getCableActivity())).toBe(1);
    await openSettings(page);
    await expect(page.locator('#cableActivitySelect')).toHaveValue('subtle');
  });

  test('prefers-reduced-motion shows Off whatever is stored', async ({ page }) => {
    await page.emulateMedia({ reducedMotion: 'reduce' });
    await gotoApp(page, 'audio=sdl&recover=0&cables=full');
    await waitForBespokeReady(page);
    const osc = await moduleId(page, 'oscillator');
    expect(await page.evaluate(() => window.__bespoke!.getCableActivity())).toBe(0);
    await page.locator('#playBtn').click();
    await page.evaluate(() => new Promise((resolve) => setTimeout(resolve, 800)));
    expect(await cableSignal(page, osc)).toBe('plain');

    await page.emulateMedia({ reducedMotion: 'no-preference' });
    await expect.poll(() => cableSignal(page, osc), { timeout: 10_000 }).toBe('active');
  });

  test('the theme changes the canvas at once and is remembered', async ({ page }) => {
    await gotoApp(page, 'recover=0');
    await waitForBespokeReady(page);
    const canvasPixel = () =>
      page.evaluate(() => {
        window.__bespoke!.renderFrame();
        const source = document.getElementById('canvas') as HTMLCanvasElement;
        const copy = document.createElement('canvas');
        copy.width = source.width;
        copy.height = source.height;
        const context = copy.getContext('2d')!;
        context.drawImage(source, 0, 0);
        // An empty spot of the canvas background, clear of the grid dots.
        return Array.from(context.getImageData(source.width - 30, source.height - 70, 1, 1).data);
      });
    const dark = await canvasPixel();
    await openSettings(page);
    await page.locator('#themeSelect').selectOption('contrast');
    expect(await page.evaluate(() => window.__bespoke!.getTheme())).toBe(2);
    expect(await canvasPixel()).toEqual([0, 0, 0, 255]);
    expect(dark).not.toEqual([0, 0, 0, 255]);

    await page.reload();
    await waitForBespokeReady(page);
    expect(await page.evaluate(() => window.__bespoke!.getTheme())).toBe(2);
    await openSettings(page);
    await page.locator('#themeSelect').selectOption('dark');
    expect(await canvasPixel()).toEqual(dark);
  });
});
