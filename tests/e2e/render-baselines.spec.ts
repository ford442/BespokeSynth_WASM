/**
 * Pixel baselines for the render-test scenes on both GPU backends, and a cross-backend check.
 *
 * Render-test scenes hold shader time at 0, so a frame is deterministic. Each project compares
 * its backend's frame with tests/fixtures/render-baseline-<baseline>-scene<N>.png:
 *   chromium         webgl          WebGL2 (ANGLE on SwiftShader GL)
 *   chromium-webgpu  webgpu         WebGPU (Dawn on SwiftShader Vulkan); WebGL2 on ANGLE/Vulkan
 *   firefox          firefox-webgl  WebGL2 (Mesa llvmpipe; headed under Xvfb, see playwright.config.ts)
 *   webkit           webkit-webgl   WebGL2 (WebKitGTK)
 * Firefox and WebKit get their own files: their header lays out differently, so the canvas is
 * another height.
 * Both backends draw from render2d.wgsl (WebGL2 through the GLSL tools/wgsl_to_glsl generates),
 * so on chromium-webgpu the two frames of a scene must also agree.
 *
 * A missing baseline is written locally and fails in CI. Refresh after an intentional visual change:
 *   UPDATE_RENDER_BASELINES=1 npx playwright test tests/e2e/render-baselines.spec.ts \
 *     --project=chromium --project=chromium-webgpu --project=webkit
 *   UPDATE_RENDER_BASELINES=1 xvfb-run -a npx playwright test tests/e2e/render-baselines.spec.ts \
 *     --project=firefox --headed
 */
import { expect, test, type Page } from '@playwright/test';
import * as fs from 'fs';
import * as path from 'path';
import { fileURLToPath } from 'node:url';
import { testRenderer, waitForBespokeReady } from './helpers';
import { comparePngs, pixelAt, type PixelDiff } from './pixelDiff';

const FIXTURES_DIR = fileURLToPath(new URL('../fixtures', import.meta.url));
/**
 * 1: synth voice, 2: drum bus, 3: every widget at three sizes, cables and clip rects,
 * 4: knob panels and live cables over frozen signal taps.
 */
const SCENES = [1, 2, 3, 4] as const;

// Same baseline on any host: fixed CSS size, 1x DPR.
test.use({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });

/**
 * Against its own baseline a frame may differ only by rasterizer drift between browser builds:
 * at most 0.1% of pixels off by more than 48 levels, and a mean difference under half a level.
 * A missing widget, a wrong colour or a broken shader is far above either.
 */
const BASELINE_LIMITS = { channelThreshold: 48, maxFraction: 0.001, maxMean: 0.5 };
/**
 * WebGPU vs WebGL2 on the same frame. Both run the same shaders, so they differ only in
 * derivative precision along SDF edges (measured: at most 12 levels on 0.015% of pixels, mean
 * 0.002). Geometry that lands exactly on a pixel centre would resolve to different rows (GL and
 * WebGPU break the tie from opposite origins), so 1px lines sit on half pixels; one that does not
 * shows up here as a full-strength row. The footer text is anchored to the canvas bottom, so the
 * bottom rows are left out in case the two pages lay out to different canvas heights.
 */
const CROSS_BACKEND_LIMITS = { channelThreshold: 24, maxFraction: 0.0005, maxMean: 0.05, ignoreBottomRows: 40 };

async function captureScene(page: Page, scene: number, renderer: 'webgl' | 'webgpu'): Promise<Buffer> {
  const errors: string[] = [];
  page.on('pageerror', (err) => errors.push(err.message));
  await page.goto(`/?renderer=${renderer}&renderTest=${scene}&recover=0`);
  await waitForBespokeReady(page);
  const backend = await page.evaluate(() => window.__bespoke?.getRendererBackend());
  expect(backend, `renderer=${renderer} came up as ${String(backend)} (${errors.join('; ')})`).toBe(renderer);
  // bespoke_render() draws unconditionally; read the canvas in the same task (WebGPU presents after it).
  const dataUrl = await page.evaluate(() => {
    window.__bespoke?.renderFrame();
    return (document.getElementById('canvas') as HTMLCanvasElement).toDataURL('image/png');
  });
  return Buffer.from(dataUrl.slice(dataUrl.indexOf(',') + 1), 'base64');
}

async function attachDiff(name: string, diff: PixelDiff): Promise<void> {
  await test.info().attach(`${name}-diff.png`, { body: diff.diffPng, contentType: 'image/png' });
}

function describeDiff(diff: PixelDiff): string {
  return JSON.stringify(diff, (key, value: unknown) => (key === 'diffPng' ? undefined : value));
}

for (const scene of SCENES) {
  test(`renderTest=${scene} matches its baseline`, async ({ page, browserName }) => {
    const renderer = testRenderer();
    const png = await captureScene(page, scene, renderer);
    const baseline = browserName === 'chromium' ? renderer : `${browserName}-${renderer}`;
    const fixture = path.join(FIXTURES_DIR, `render-baseline-${baseline}-scene${scene}.png`);

    // The way to a baseline for a browser that is not installed: take it from the CI report.
    await test.info().attach('actual.png', { body: png, contentType: 'image/png' });
    const missing = !fs.existsSync(fixture);
    // CI writes nothing it would then throw away: a scene without a baseline is a failure there.
    if (process.env.UPDATE_RENDER_BASELINES === '1' || (missing && !process.env.CI)) {
      fs.mkdirSync(FIXTURES_DIR, { recursive: true });
      fs.writeFileSync(fixture, png);
      test.info().annotations.push({ type: 'note', description: `Wrote baseline ${fixture}` });
      return;
    }
    expect(
      missing,
      `no baseline ${path.basename(fixture)}: check the attached actual.png, then commit it under tests/fixtures`,
    ).toBe(false);

    const diff = await comparePngs(page, png, fs.readFileSync(fixture), {
      channelThreshold: BASELINE_LIMITS.channelThreshold,
    });
    await attachDiff('baseline', diff);
    const stats = describeDiff(diff);
    expect(diff.actualSize, `frame size vs ${path.basename(fixture)}`).toEqual(diff.expectedSize);
    expect(diff.differingFraction, stats).toBeLessThanOrEqual(BASELINE_LIMITS.maxFraction);
    expect(diff.meanAbsDiff, stats).toBeLessThanOrEqual(BASELINE_LIMITS.maxMean);
  });

  test(`renderTest=${scene} looks the same on WebGPU and WebGL2`, async ({ browser, page }) => {
    test.skip(testRenderer() !== 'webgpu', 'needs a browser with both backends (chromium-webgpu)');
    const webgpu = await captureScene(page, scene, 'webgpu');
    const webglPage = await browser.newPage({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    try {
      const webgl = await captureScene(webglPage, scene, 'webgl');
      const diff = await comparePngs(page, webgpu, webgl, CROSS_BACKEND_LIMITS);
      await attachDiff('webgpu-vs-webgl', diff);
      const stats = describeDiff(diff);
      expect(diff.actualSize[0], 'canvas width').toBe(diff.expectedSize[0]);
      // Both write shader colours to an 8-bit target without conversion: the canvas title bar's
      // Color(0.1, 0.1, 0.12) is (26, 26, 31). An sRGB render target (WebGPU *-srgb format or an
      // sRGB framebuffer) would encode it to about (89, 89, 97) and fail here on one backend.
      if (scene !== 3) {
        for (const [name, frame] of [['WebGPU', webgpu], ['WebGL2', webgl]] as const) {
          expect(await pixelAt(page, frame, 600, 20), `${name} title bar colour`).toEqual([26, 26, 31, 255]);
        }
      }
      expect(diff.differingFraction, stats).toBeLessThanOrEqual(CROSS_BACKEND_LIMITS.maxFraction);
      expect(diff.meanAbsDiff, stats).toBeLessThanOrEqual(CROSS_BACKEND_LIMITS.maxMean);
    } finally {
      await webglPage.close();
    }
  });
}
