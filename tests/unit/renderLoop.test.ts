import assert from 'node:assert/strict';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { OFFSCREEN_FRAME_INTERVAL_MS, startRenderLoop } from '../../src/app/renderLoop.ts';

// The loop's contract with the module: one cheap render_if_needed per animation frame, deltas measured
// from the last frame that drew, throttling while off-screen, a forced redraw when the page returns.

const g = globalThis as Record<string, unknown>;
const callbacks: Array<(timestamp: number) => void> = [];
let nextId = 1;
g.requestAnimationFrame = (callback: (timestamp: number) => void) => {
  callbacks.push(callback);
  return nextId++;
};
g.cancelAnimationFrame = () => {
  callbacks.length = 0;
};

type IntersectCallback = (entries: Array<{ isIntersecting: boolean }>) => void;
const observer: { callback: IntersectCallback | null } = { callback: null };
const intersect = (entries: Array<{ isIntersecting: boolean }>): void => observer.callback?.(entries);
let observerDisconnected = false;
g.IntersectionObserver = class {
  constructor(callback: (entries: Array<{ isIntersecting: boolean }>) => void) {
    observer.callback = callback;
  }
  observe(): void {}
  disconnect(): void {
    observerDisconnected = true;
  }
};

const listeners = new Map<string, () => void>();
let visibility = 'visible';
g.document = {
  get visibilityState() {
    return visibility;
  },
  addEventListener: (type: string, listener: () => void) => void listeners.set(type, listener),
  removeEventListener: (type: string) => void listeners.delete(type),
};

class FakeModule {
  neededFrames: boolean[] = [];
  deltas: number[] = [];
  redraws = 0;
  renders = 0;
  private cursor = 0;
  /** Answers the loop gets from `_bespoke_render_if_needed`, in order; 0 once they run out. */
  answers: number[] = [];
  _bespoke_set_frame_delta(delta: number): void {
    this.deltas.push(delta);
  }
  _bespoke_render_if_needed(): number {
    this.renders += 1;
    return this.answers[this.cursor++] ?? 0;
  }
  _bespoke_request_redraw(): void {
    this.redraws += 1;
  }
}

const run = (frames: number, startMs: number, stepMs: number) => {
  for (let i = 0; i < frames; i++) {
    const next = callbacks.shift();
    assert.ok(next, 'the loop keeps asking for animation frames');
    next(startMs + i * stepMs);
  }
};

// An idle patch: every frame asks, none draws, the loop keeps running.
{
  const fake = new FakeModule();
  const draws: number[] = [];
  let before = 0;
  const handle = startRenderLoop({
    module: fake as unknown as BespokeSynthModule,
    canvas: {} as HTMLCanvasElement,
    beforeFrame: () => (before += 1),
    onDraw: (ms) => draws.push(ms),
  });
  run(60, 1000, 16.7);
  assert.equal(fake.renders, 60, 'one render_if_needed per animation frame');
  assert.equal(before, 60, 'the telemetry hook still runs every frame');
  assert.equal(handle.getFrameCount(), 60);
  assert.equal(handle.getDrawnCount(), 0, 'nothing was drawn');
  assert.equal(draws.length, 0, 'and no draw time was reported');
  handle.stop();
  assert.equal(observerDisconnected, true, 'stopping releases the observer');
  assert.equal(listeners.size, 0, 'and the visibility listener');
}

// Deltas run from the last frame that drew, capped, so an animation does not jump after a long idle.
{
  const fake = new FakeModule();
  fake.answers = [1, 0, 0, 1];
  const handle = startRenderLoop({ module: fake as unknown as BespokeSynthModule, canvas: {} as HTMLCanvasElement });
  run(4, 5000, 100); // frames at 5000, 5100, 5200, 5300
  assert.equal(handle.getDrawnCount(), 2);
  // Frame 1 follows loop start; later deltas count from the frame that drew.
  assert.ok(Math.abs(fake.deltas[1] - 0.1) < 1e-9, 'capped at 0.1 s');
  assert.ok(Math.abs(fake.deltas[3] - 0.1) < 1e-9, 'a draw after idle gets the capped gap');
  handle.stop();
}

// Off-screen: animation frames still arrive, drawing is throttled to about 30 Hz.
{
  const fake = new FakeModule();
  fake.answers = Array.from({ length: 200 }, () => 1);
  const handle = startRenderLoop({ module: fake as unknown as BespokeSynthModule, canvas: {} as HTMLCanvasElement });
  run(1, 0, 16.7);
  intersect([{ isIntersecting: false }]);
  const before = fake.renders;
  run(120, 100, 1000 / 60); // two seconds at 60 Hz
  const asked = fake.renders - before;
  const expected = Math.round(2000 / OFFSCREEN_FRAME_INTERVAL_MS);
  assert.ok(asked >= expected - 4 && asked <= expected + 4, `drew ${asked} times in 2 s off-screen, expected about ${expected}`);
  const redrawsBefore = fake.redraws;
  intersect([{ isIntersecting: true }]);
  assert.equal(fake.redraws, redrawsBefore + 1, 'coming back on screen forces a redraw');
  handle.stop();
}

// A tab brought to the front redraws.
{
  const fake = new FakeModule();
  const handle = startRenderLoop({ module: fake as unknown as BespokeSynthModule, canvas: {} as HTMLCanvasElement });
  visibility = 'hidden';
  listeners.get('visibilitychange')?.();
  assert.equal(fake.redraws, 0, 'hiding asks for nothing');
  visibility = 'visible';
  listeners.get('visibilitychange')?.();
  assert.equal(fake.redraws, 1, 'showing forces a redraw');
  handle.requestRedraw();
  assert.equal(fake.redraws, 2);
  handle.stop();
}

// A trap stops the loop and reports it once.
{
  const fake = new FakeModule();
  fake._bespoke_render_if_needed = () => {
    throw new Error('unreachable');
  };
  const errors: unknown[] = [];
  const quiet = console.error;
  console.error = () => undefined;
  const handle = startRenderLoop({
    module: fake as unknown as BespokeSynthModule,
    canvas: {} as HTMLCanvasElement,
    onError: (error) => errors.push(error),
  });
  run(1, 0, 16);
  console.error = quiet;
  assert.equal(errors.length, 1);
  assert.equal(callbacks.length, 0, 'no further frames are requested');
  handle.stop();
}

console.log('renderLoop tests passed');
