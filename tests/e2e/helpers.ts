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
      return hasApi && statusHidden === true;
    },
    { timeout },
  );
}