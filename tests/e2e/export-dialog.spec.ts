import { readFile } from 'node:fs/promises';
import { test, expect, type Download, type Page } from '@playwright/test';
import { chooseFileMenuItem, gotoApp, waitForBespokeReady } from './helpers';

/** The entries of a store-only zip, in order. */
function zipEntries(zip: Buffer): Array<{ name: string; data: Buffer }> {
  const entries: Array<{ name: string; data: Buffer }> = [];
  let at = 0;
  while (zip.readUInt32LE(at) === 0x04034b50) {
    const size = zip.readUInt32LE(at + 18);
    const nameLength = zip.readUInt16LE(at + 26);
    const name = zip.toString('utf8', at + 30, at + 30 + nameLength);
    const start = at + 30 + nameLength + zip.readUInt16LE(at + 28);
    entries.push({ name, data: zip.subarray(start, start + size) });
    at = start + size;
  }
  return entries;
}

function wavInfo(wav: Buffer): { bits: number; rate: number; seconds: number; peak: number } {
  const bits = wav.readUInt16LE(34);
  const rate = wav.readUInt32LE(24);
  const bytes = wav.readUInt32LE(40);
  let peak = 0;
  for (let at = 44; at < 44 + bytes; at += bits / 8) {
    const value = bits === 32 ? wav.readFloatLE(at) : wav.readIntLE(at, bits / 8) / 2 ** (bits - 1);
    peak = Math.max(peak, Math.abs(value));
  }
  return { bits, rate, seconds: bytes / (rate * 2 * (bits / 8)), peak };
}

async function openExport(page: Page): Promise<void> {
  await chooseFileMenuItem(page, 'exportWavBtn');
  await expect(page.locator('#exportDialog')).toBeVisible();
}

async function exportDownload(page: Page): Promise<{ download: Download; bytes: Buffer }> {
  const [download] = await Promise.all([
    page.waitForEvent('download', { timeout: 90_000 }),
    page.locator('#exportStartBtn').click(),
  ]);
  return { download, bytes: await readFile(await download.path()) };
}

test.describe('Export dialog', () => {
  test.beforeEach(async ({ page }) => {
    await gotoApp(page, 'renderTest=2&recover=0');
    await waitForBespokeReady(page);
  });

  test('a 16-bar stem export shows progress without stalling the page', async ({ page }) => {
    test.setTimeout(150_000);
    await openExport(page);
    await page.locator('#exportLength').fill('16');
    await page.locator('#exportContent').selectOption('stems');
    await expect(page.locator('#exportSummary')).toHaveText(/ s at \d+ BPM/);
    await expect(page.locator('#exportStems input:checked').first()).toBeVisible();
    const stemCount = await page.locator('#exportStems input:checked').count();
    const bpm = Number((await page.locator('#exportSummary').textContent())!.match(/at (\d+) BPM/)![1]);

    // The longest gap between timer ticks and the progress values seen while it renders.
    await page.evaluate(() => {
      const probe = { worst: 0, progress: [] as number[] };
      let last = performance.now();
      const timer = window.setInterval(() => {
        const now = performance.now();
        probe.worst = Math.max(probe.worst, now - last);
        last = now;
        const bar = document.querySelector<HTMLProgressElement>('#exportProgress')!;
        if (!bar.hidden) probe.progress.push(bar.value);
      }, 20);
      Object.assign(window, { exportProbe: probe, stopExportProbe: () => window.clearInterval(timer) });
    });

    const { download, bytes } = await exportDownload(page);
    const probe = await page.evaluate(() => {
      const w = window as unknown as { exportProbe: { worst: number; progress: number[] }; stopExportProbe(): void };
      w.stopExportProbe();
      return w.exportProbe;
    });

    expect(download.suggestedFilename()).toMatch(/-stems\.zip$/);
    const entries = zipEntries(bytes);
    expect(entries.map((entry) => entry.name)[0]).toBe('master.wav');
    expect(entries).toHaveLength(stemCount + 1);
    const master = wavInfo(entries[0].data);
    expect(master.bits).toBe(32);
    expect(master.seconds).toBeGreaterThanOrEqual((16 * 4 * 60) / bpm - 0.01);
    expect(master.peak).toBeGreaterThan(0.05);
    for (const entry of entries) expect(entry.data.length).toBe(entries[0].data.length);

    expect(new Set(probe.progress).size).toBeGreaterThan(2);
    // Generous for a loaded CI runner; rendering this on the main thread takes seconds.
    expect(probe.worst).toBeLessThan(750);
    await expect(page.locator('#exportStatus')).toContainText('Exported');
  });

  test('format, rate and normalize are honoured', async ({ page }) => {
    await openExport(page);
    await page.locator('#exportLength').fill('2');
    await page.locator('#exportUnit').selectOption('seconds');
    await page.locator('#exportTail').uncheck();
    await page.locator('#exportBits').selectOption('24');
    await page.locator('#exportRate').selectOption('96000');
    await page.locator('#exportNormalize').check();
    const { download, bytes } = await exportDownload(page);
    expect(download.suggestedFilename()).toMatch(/\.wav$/);
    const wav = wavInfo(bytes);
    expect(wav.bits).toBe(24);
    expect(wav.rate).toBe(96000);
    expect(wav.seconds).toBeCloseTo(2, 3);
    // -1 dBFS, give or take what resampling does to the peak.
    expect(wav.peak).toBeGreaterThan(0.8);
    expect(wav.peak).toBeLessThanOrEqual(1);
  });

  test('Cancel stops the render and Escape returns focus to File', async ({ page }) => {
    await openExport(page);
    await page.locator('#exportLength').fill('600');
    await page.locator('#exportUnit').selectOption('seconds');
    await page.locator('#exportStartBtn').click();
    await expect(page.locator('#exportProgress')).toBeVisible();
    await page.locator('#exportCancelBtn').click();
    await expect(page.locator('#exportStatus')).toHaveText('Export cancelled.');
    await expect(page.locator('#exportProgress')).toBeHidden();
    await expect(page.locator('#exportStartBtn')).toBeEnabled();
    await page.keyboard.press('Escape');
    await expect(page.locator('#exportDialog')).toBeHidden();
    await expect(page.locator('#fileMenuBtn')).toBeFocused();
  });
});
