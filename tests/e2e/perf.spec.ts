import { test, expect } from '@playwright/test';
import { mkdirSync, writeFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { gotoApp, waitForBespokeReady } from './helpers';
import type { AudioHealth } from '../../src/audio/audioHealth';

/**
 * Idle power and playback health on the drum bus scene (?renderTest=2).
 *
 * The numbers are written to PERF_E2E_OUT (default test-results/perf-e2e.json); CI uploads that
 * file on every run through scripts/collect_perf.py, next to the C++ engine benchmark.
 */

const IDLE_SECONDS = 5;
const PLAY_SECONDS = 10;
/** Draws per second an idle patch may make. The page draws once on load and on a tooltip dwell. */
const IDLE_RENDER_CEILING_PER_SECOND = 1;
const OUT_PATH = resolve(process.env.PERF_E2E_OUT ?? 'test-results/perf-e2e.json');

interface AudioContextSpy {
  __audioContextsCreated: number;
}

test.describe('Performance', () => {
  test.setTimeout(120_000);

  test('idle patch is quiet, then plays without underruns', async ({ page, browserName }) => {
    test.skip(browserName !== 'chromium', 'the CI perf numbers come from Chromium');
    // Count every AudioContext the page constructs, including the ones a library makes.
    await page.addInitScript(() => {
      const w = window as unknown as AudioContextSpy & Record<string, unknown>;
      w.__audioContextsCreated = 0;
      for (const name of ['AudioContext', 'webkitAudioContext']) {
        const Original = w[name] as typeof AudioContext | undefined;
        if (!Original) continue;
        w[name] = new Proxy(Original, {
          construct(target, args, newTarget) {
            w.__audioContextsCreated += 1;
            return Reflect.construct(target, args, newTarget) as object;
          },
        });
      }
    });

    await gotoApp(page, 'renderTest=2&recover=0');
    await waitForBespokeReady(page);

    // --- No audio before a gesture ---------------------------------------------------------
    const contextsBeforeGesture = await page.evaluate(
      () => (window as unknown as AudioContextSpy).__audioContextsCreated,
    );
    expect(contextsBeforeGesture, 'no AudioContext may exist before the first gesture').toBe(0);

    // --- Idle: nothing draws, nothing is edited ---------------------------------------------
    await page.evaluate(() => new Promise((r) => setTimeout(r, 800)));
    const idle = await page.evaluate(async (seconds) => {
      const api = window.__bespoke!;
      api.resetHostCounters();
      const generation = api.getEditGeneration();
      const hostStart = api.getHostFrameCount();
      const t0 = performance.now();
      await new Promise((r) => setTimeout(r, seconds * 1000));
      const elapsedS = (performance.now() - t0) / 1000;
      return {
        elapsedS,
        renderCalls: api.getHostRenderCount(),
        skippedCalls: api.getHostRenderSkipCount(),
        hostFrames: api.getHostFrameCount() - hostStart,
        generationDelta: api.getEditGeneration() - generation,
        needsRedraw: api.getRenderStats().needsRedraw,
        gpuPowerPreference: api.getRenderStats().gpuPowerPreference,
      };
    }, IDLE_SECONDS);

    const idleRenderPerSecond = idle.renderCalls / idle.elapsedS;
    expect(idle.hostFrames).toBeGreaterThan(IDLE_SECONDS * 10);
    expect(idleRenderPerSecond).toBeLessThanOrEqual(IDLE_RENDER_CEILING_PER_SECOND);
    expect(idle.generationDelta, 'an idle patch must not change its edit generation').toBe(0);
    expect(idle.needsRedraw).toBe(false);
    expect(idle.gpuPowerPreference).toBe('low');
    expect(
      await page.evaluate(() => (window as unknown as AudioContextSpy).__audioContextsCreated),
      'idling must not create an AudioContext',
    ).toBe(0);

    // --- Play ------------------------------------------------------------------------------
    // Playwright's click is a user gesture, which the AudioContext needs to start.
    await page.evaluate(() => window.__bespoke!.resetHostCounters());
    await page.evaluate(() => window.__bespoke!.play());
    await expect.poll(() => page.evaluate(() => window.__bespoke!.getAudioStatus().state)).toBe('running');
    await page.evaluate(() => new Promise((r) => setTimeout(r, 1500)));

    const playStart = await page.evaluate(() => {
      const api = window.__bespoke!;
      api.resetHostCounters();
      return { health: api.getAudioHealth() as AudioHealth, t: performance.now() };
    });
    await page.evaluate((s) => new Promise((r) => setTimeout(r, s * 1000)), PLAY_SECONDS);
    const playEnd = await page.evaluate(() => {
      const api = window.__bespoke!;
      return {
        health: api.getAudioHealth() as AudioHealth,
        t: performance.now(),
        renderCalls: api.getHostRenderCount(),
        stats: api.getRenderStats(),
        contexts: (window as unknown as AudioContextSpy).__audioContextsCreated,
      };
    });

    const playSeconds = (playEnd.t - playStart.t) / 1000;
    const underruns = playEnd.health.underrunCount - playStart.health.underrunCount;
    const histogram = playEnd.health.blockTimeHistogram ?? [];
    const overrunBlocks = histogram.slice(-2).reduce((a, b) => a + b, 0);

    const report = {
      scene: 'renderTest=2',
      renderer: await page.evaluate(() => window.__bespoke!.getRendererBackend()),
      idle: {
        seconds: idle.elapsedS,
        renderCalls: idle.renderCalls,
        renderCallsPerSecond: idleRenderPerSecond,
        skippedCalls: idle.skippedCalls,
        hostFrames: idle.hostFrames,
        editGenerationDelta: idle.generationDelta,
        ceilingPerSecond: IDLE_RENDER_CEILING_PER_SECOND,
      },
      play: {
        seconds: playSeconds,
        backend: playEnd.health.backend,
        underruns,
        externalUnderruns: playEnd.health.externalUnderrunCount - playStart.health.externalUnderrunCount,
        callbacks: playEnd.health.callbackCount - playStart.health.callbackCount,
        maxProcessTimeMs: playEnd.health.maxProcessTimeMs,
        lastProcessTimeMs: playEnd.health.lastProcessTimeMs,
        cpuLoad: playEnd.health.cpuLoad,
        blockTimeHistogram: histogram,
        overrunBlocks,
        renderCallsPerSecond: playEnd.renderCalls / playSeconds,
        frameP95Ms: playEnd.stats.p95Ms,
        audioContextsCreated: playEnd.contexts,
      },
    };

    mkdirSync(dirname(OUT_PATH), { recursive: true });
    writeFileSync(OUT_PATH, `${JSON.stringify(report, null, 2)}\n`);
    await test.info().attach('perf-e2e.json', { body: JSON.stringify(report, null, 2), contentType: 'application/json' });

    expect(underruns, `underruns while playing ${PLAY_SECONDS}s`).toBe(0);
    expect(playEnd.health.engineError ?? '').toBe('');
    expect(playEnd.contexts, 'one AudioContext serves every backend').toBe(1);
    expect(playEnd.health.callbackCount - playStart.health.callbackCount).toBeGreaterThan(0);
  });
});
