import { expect, test, type Page } from '@playwright/test';

/**
 * Renderer the app is loaded with: the project's `metadata.renderer` (`chromium-webgpu` runs
 * WebGPU on SwiftShader Vulkan; the other projects run WebGL2), overridable with
 * PLAYWRIGHT_RENDERER=webgpu|webgl.
 */
export function testRenderer(): 'webgl' | 'webgpu' {
  const fromEnv = process.env.PLAYWRIGHT_RENDERER;
  if (fromEnv === 'webgpu' || fromEnv === 'webgl') return fromEnv;
  let fromProject: unknown;
  try {
    fromProject = (test.info().project.metadata as { renderer?: unknown } | undefined)?.renderer;
  } catch {
    // Outside a running test (module scope): no project to ask.
  }
  return fromProject === 'webgpu' ? 'webgpu' : 'webgl';
}

/**
 * Backends a feature test should pass on: SDL2 plays the graph on the main thread; `worklet`
 * (the cross-origin-isolated default) runs it in the AudioWorklet engine module.
 */
export const AUDIO_BACKENDS = ['sdl', 'worklet'] as const;

export async function gotoApp(page: Page, query = '', basePath = '/'): Promise<void> {
  const renderer = testRenderer();
  const suffix = query ? `&${query}` : '';
  await page.goto(`${basePath}?renderer=${renderer}${suffix}`);
  await expect(page).toHaveTitle(/BespokeSynth WASM/i, { timeout: 5000 });
  await expect(page.locator('#canvas')).toBeVisible({ timeout: 5000 });
}

export async function waitForBespokeReady(page: Page, timeout = 60000): Promise<void> {
  await page.waitForFunction(
    () => {
      const hasApi = window.__bespoke?.getRendererBackend !== undefined;
      const statusHidden = document.querySelector('#status')?.classList.contains('hidden');
      // Init completes with the basic shader pipelines; the other widgets' arrive a little later.
      const drawable = hasApi && window.__bespoke?.getRenderStats().pendingPipelines === 0;
      return drawable && statusHidden === true;
    },
    { timeout },
  );
}
/** Page coordinates of the middle of a module's control, found by name (not by pixel arithmetic). */
export async function controlCenter(page: Page, moduleId: number, name: string): Promise<{ x: number; y: number }> {
  const rect = await page.evaluate(([id, control]) => window.__bespoke!.getControlRect(id, control), [
    moduleId,
    name,
  ] as const);
  if (!rect) throw new Error(`module ${moduleId} shows no control "${name}"`);
  const box = await page.locator('#canvas').boundingBox();
  if (!box) throw new Error('canvas has no box');
  return { x: box.x + rect.x + rect.width / 2, y: box.y + rect.y + rect.height / 2 };
}
