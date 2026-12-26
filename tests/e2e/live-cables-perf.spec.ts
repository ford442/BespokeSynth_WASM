/**
 * Frame cost of live cables on a full canvas: 100 modules and 150 cables on screen, playing, with
 * every signal tap slot watched. Runs on WebGL2 (`chromium`) and WebGPU (`chromium-webgpu`).
 *
 * The time is what the page spends in a drawn frame (building the scene and submitting it), on a
 * software GPU in CI. The numbers go to test-results/perf-live-cables-<renderer>.json.
 */
import { expect, test } from '@playwright/test';
import { mkdirSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { gotoApp, testRenderer, waitForBespokeReady } from './helpers';

const FRAME_BUDGET_MS = 1000 / 60;
const MEASURE_SECONDS = 5;

interface PatchModule {
  id: number;
  type: string;
  position: { x: number; y: number };
}
interface PatchState {
  wasm: { canvas: { offset_x: number; offset_y: number; scale: number } };
  modules: PatchModule[];
  connections: unknown[];
}

test('100 modules and 150 live cables draw inside the frame budget', async ({ page, browserName }) => {
  test.skip(browserName !== 'chromium', 'the numbers come from Chromium');
  test.setTimeout(120_000);
  await gotoApp(page, 'recover=0&cables=full');
  await waitForBespokeReady(page);

  // 25 voices of oscillator -> filter -> gain -> output with an LFO on each: 100 modules beside
  // the transport, scale and output, and 6 cables a voice.
  const built = await page.evaluate(() => {
    const api = window.__bespoke!;
    const state = JSON.parse(api.getStateJson()) as PatchState;
    const prototype = (type: string) => state.modules.find((m) => m.type === type)!;
    const modules = state.modules.filter((m) => ['transport', 'scale', 'output'].includes(m.type));
    const output = prototype('output').id;
    let nextId = Math.max(...state.modules.map((m) => m.id)) + 1;
    const add = (type: string, x: number, y: number): number => {
      const copy = JSON.parse(JSON.stringify(prototype(type))) as PatchModule;
      copy.id = nextId++;
      copy.position = { x, y };
      modules.push(copy);
      return copy.id;
    };
    const connections: unknown[] = [];
    const link = (source: number, sourcePort: number, dest: number, destPort: number) =>
      connections.push({
        source: { module: source, port: sourcePort },
        destination: { module: dest, port: destPort },
        source_module_id: source,
        source_port_index: sourcePort,
        dest_module_id: dest,
        dest_port_index: destPort,
      });
    for (let voice = 0; voice < 25; voice += 1) {
      const x = 40 + (voice % 5) * 700;
      const y = 220 + Math.floor(voice / 5) * 300;
      const osc = add('oscillator', x, y);
      const filter = add('filter', x + 190, y);
      const gain = add('gain', x + 380, y);
      const lfo = add('lfo', x + 190, y + 140);
      link(osc, 0, filter, 0);
      link(filter, 0, gain, 0);
      link(lfo, 0, filter, 1);
      link(gain, 0, output, 0);
      link(osc, 0, gain, 0);
      link(lfo, 0, gain, 1);
    }
    state.modules = modules;
    state.connections = connections;
    // The whole patch on a 1280 px wide canvas.
    state.wasm.canvas = { offset_x: 10, offset_y: 0, scale: 0.34 };
    const loaded = api.loadStateJson(JSON.stringify(state));
    return { loaded, modules: api.getModuleCount(), cables: connections.length };
  });
  expect(built.loaded).toBeTruthy();
  expect(built.modules).toBeGreaterThanOrEqual(100);
  expect(built.cables).toBe(150);

  await page.locator('#playBtn').click();
  const watched = () =>
    page.evaluate(() => {
      const api = window.__bespoke!;
      return api.getModules().filter((m) => api.getCableSignal(m.id) !== 'plain').length;
    });
  // 100 sources, 64 slots: every slot is in use.
  await expect.poll(watched, { timeout: 20_000 }).toBe(64);
  await page.evaluate(() => new Promise((r) => setTimeout(r, 2000)));

  const measured = await page.evaluate(async (seconds) => {
    const api = window.__bespoke!;
    const before = api.getRenderStats();
    const start = performance.now();
    await new Promise((r) => setTimeout(r, seconds * 1000));
    const after = api.getRenderStats();
    return {
      seconds: (performance.now() - start) / 1000,
      drawnFrames: after.drawnFrames - before.drawnFrames,
      hostFrames: after.hostFrames - before.hostFrames,
      p50Ms: after.p50Ms,
      p95Ms: after.p95Ms,
      maxMs: after.maxMs,
    };
  }, MEASURE_SECONDS);

  const renderer = testRenderer();
  const report = { bench: 'live_cables_100_modules_150_cables', renderer, watched: 64, ...built, ...measured, budgetMs: FRAME_BUDGET_MS };
  const out = resolve(process.env.PERF_LIVE_CABLES_OUT ?? `test-results/perf-live-cables-${renderer}.json`);
  mkdirSync(resolve(out, '..'), { recursive: true });
  writeFileSync(out, `${JSON.stringify(report, null, 2)}\n`);
  await test.info().attach('perf-live-cables.json', { body: JSON.stringify(report, null, 2), contentType: 'application/json' });
  console.log(`BESPOKE_PERF_JSON ${JSON.stringify(report)}`);

  expect(measured.drawnFrames, 'live cables keep drawing').toBeGreaterThan(MEASURE_SECONDS * 5);
  // The median is the claim; the p95 and the slowest frame are recorded, not asserted: on a shared
  // machine with a software GPU one slow frame is not a regression. (Run one project at a time:
  // two software-rendered browsers side by side take each other's cores.)
  expect(measured.p50Ms, 'median frame time').toBeLessThan(FRAME_BUDGET_MS);
});
