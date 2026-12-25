/**
 * Pixel comparison for canvas captures, decoded in the browser (no PNG library needed).
 *
 * Both images are drawn into an OffscreenCanvas and compared over their overlapping area,
 * per pixel, by the largest RGB channel difference. A diff image (red = difference, dimmed
 * green = expected) is returned for attaching to a failing test.
 */
import type { Page } from '@playwright/test';

export interface PixelDiffOptions {
  /** Rows at the bottom of the overlap left out (e.g. a bottom-anchored footer). */
  ignoreBottomRows?: number;
  /** A pixel "differs" when its largest channel difference exceeds this (0-255). */
  channelThreshold?: number;
}

export interface PixelDiff {
  actualSize: [number, number];
  expectedSize: [number, number];
  /** Compared area: the overlap of both images, minus ignored rows. */
  comparedSize: [number, number];
  /** Mean absolute difference over all compared RGB channels (0-255). */
  meanAbsDiff: number;
  maxChannelDiff: number;
  /** Pixels whose largest channel difference exceeds channelThreshold. */
  differingPixels: number;
  /** differingPixels / compared pixels. */
  differingFraction: number;
  diffPng: Buffer;
}

export async function comparePngs(
  page: Page,
  actual: Buffer,
  expected: Buffer,
  options: PixelDiffOptions = {},
): Promise<PixelDiff> {
  const result = await page.evaluate(
    async ([actualUrl, expectedUrl, ignoreBottomRows, threshold]) => {
      const decode = async (url: string) => {
        const img = new Image();
        img.src = url;
        await img.decode();
        const canvas = new OffscreenCanvas(img.width, img.height);
        const ctx = canvas.getContext('2d');
        if (!ctx) throw new Error('no 2d context');
        ctx.drawImage(img, 0, 0);
        return { width: img.width, height: img.height, data: ctx.getImageData(0, 0, img.width, img.height).data };
      };
      const a = await decode(actualUrl);
      const e = await decode(expectedUrl);
      const width = Math.min(a.width, e.width);
      const height = Math.max(0, Math.min(a.height, e.height) - ignoreBottomRows);

      const diffCanvas = new OffscreenCanvas(Math.max(width, 1), Math.max(height, 1));
      const diffCtx = diffCanvas.getContext('2d');
      if (!diffCtx) throw new Error('no 2d context');
      const diff = diffCtx.createImageData(Math.max(width, 1), Math.max(height, 1));

      let sum = 0;
      let max = 0;
      let differing = 0;
      for (let y = 0; y < height; y++) {
        for (let x = 0; x < width; x++) {
          const ia = (y * a.width + x) * 4;
          const ie = (y * e.width + x) * 4;
          let pixelMax = 0;
          for (let c = 0; c < 3; c++) {
            const d = Math.abs(a.data[ia + c] - e.data[ie + c]);
            sum += d;
            if (d > pixelMax) pixelMax = d;
          }
          if (pixelMax > max) max = pixelMax;
          if (pixelMax > threshold) differing++;
          const o = (y * width + x) * 4;
          diff.data[o] = pixelMax > threshold ? 255 : Math.min(255, pixelMax * 4);
          diff.data[o + 1] = e.data[ie + 1] >> 2;
          diff.data[o + 2] = e.data[ie + 2] >> 2;
          diff.data[o + 3] = 255;
        }
      }
      diffCtx.putImageData(diff, 0, 0);
      const blob = await diffCanvas.convertToBlob({ type: 'image/png' });
      const bytes = new Uint8Array(await blob.arrayBuffer());
      let binary = '';
      for (let i = 0; i < bytes.length; i += 0x8000) {
        binary += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
      }
      const pixels = Math.max(width * height, 1);
      return {
        actualSize: [a.width, a.height] as [number, number],
        expectedSize: [e.width, e.height] as [number, number],
        comparedSize: [width, height] as [number, number],
        meanAbsDiff: sum / (pixels * 3),
        maxChannelDiff: max,
        differingPixels: differing,
        differingFraction: differing / pixels,
        diffBase64: btoa(binary),
      };
    },
    [
      `data:image/png;base64,${actual.toString('base64')}`,
      `data:image/png;base64,${expected.toString('base64')}`,
      options.ignoreBottomRows ?? 0,
      options.channelThreshold ?? 32,
    ] as const,
  );
  const { diffBase64, ...rest } = result;
  return { ...rest, diffPng: Buffer.from(diffBase64, 'base64') };
}

/** RGBA of one pixel of a PNG capture. */
export async function pixelAt(page: Page, png: Buffer, x: number, y: number): Promise<[number, number, number, number]> {
  return page.evaluate(
    async ([url, px, py]) => {
      const img = new Image();
      img.src = url;
      await img.decode();
      const canvas = new OffscreenCanvas(img.width, img.height);
      const ctx = canvas.getContext('2d');
      if (!ctx) throw new Error('no 2d context');
      ctx.drawImage(img, 0, 0);
      const [r, g, b, a] = ctx.getImageData(px, py, 1, 1).data;
      return [r, g, b, a] as [number, number, number, number];
    },
    [`data:image/png;base64,${png.toString('base64')}`, x, y] as const,
  );
}
