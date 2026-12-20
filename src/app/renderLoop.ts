import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';

export interface RenderLoopHandle {
  stop: () => void;
  /** Animation frames the loop has seen (whether or not they drew). */
  getFrameCount: () => number;
  /** Frames that actually drew (`bespoke_render_if_needed` returned 1). */
  getDrawnCount: () => number;
  /** The next frame draws regardless: the page became visible, a canvas context was restored. */
  requestRedraw: () => void;
}

export interface RenderLoopOptions {
  module: BespokeSynthModule;
  canvas: HTMLCanvasElement;
  /** Runs on every animation frame, e.g. to mirror worklet-engine telemetry into the UI module. */
  beforeFrame?: () => void;
  /** A frame threw (a WASM trap, or a hook failed). The loop has stopped; nothing else reports it. */
  onError?: (error: unknown) => void;
  /** A frame was drawn and took `ms` on the main thread (idle frames report nothing). */
  onDraw?: (ms: number) => void;
}

/** While the canvas is scrolled fully out of the viewport the loop draws at about this rate. */
export const OFFSCREEN_FRAME_INTERVAL_MS = 1000 / 30;
/** Animation-frame timestamps jitter; without slack a 30 Hz cap on a 60 Hz display lands on 20 Hz. */
const OFFSCREEN_SLACK_MS = 4;

/** The longest frame delta handed to the shaders: a draw after a long idle must not jump an animation. */
const MAX_FRAME_DELTA_SECONDS = 0.1;

/**
 * Owns the sole requestAnimationFrame driver for the canvas.
 *
 * Every animation frame asks the module to draw only if something changed (`bespoke_render_if_needed`:
 * input, a control, a publish, a running animation, or a meter that is due at its live rate), so an
 * idle patch costs a few cheap calls per frame and no GPU work. A hidden tab gets no animation
 * frames from the browser at all; a canvas that is fully off-screen is throttled here to about 30 Hz.
 */
export function startRenderLoop(options: RenderLoopOptions): RenderLoopHandle {
  let animationFrameId: number | null = null;
  let lastDrawTimestamp = performance.now();
  let hostFrameCount = 0;
  let drawnCount = 0;
  let onScreen = true;
  const cleanups: Array<() => void> = [];

  const requestRedraw = () => {
    try {
      options.module._bespoke_request_redraw();
    } catch {
      // A trapped module is reported by the frame that hits it.
    }
  };

  if (typeof IntersectionObserver === 'function') {
    const observer = new IntersectionObserver((entries) => {
      const entry = entries[entries.length - 1];
      const visible = entry.isIntersecting;
      if (visible && !onScreen) requestRedraw();
      onScreen = visible;
    });
    observer.observe(options.canvas);
    cleanups.push(() => observer.disconnect());
  }

  if (typeof document !== 'undefined') {
    // A tab brought back to the front may have lost its canvas contents.
    const onVisibility = () => {
      if (document.visibilityState === 'visible') requestRedraw();
    };
    document.addEventListener('visibilitychange', onVisibility);
    cleanups.push(() => document.removeEventListener('visibilitychange', onVisibility));
  }

  const renderFrame = (timestamp: number) => {
    try {
      options.beforeFrame?.();
      if (onScreen || timestamp - lastDrawTimestamp >= OFFSCREEN_FRAME_INTERVAL_MS - OFFSCREEN_SLACK_MS) {
        const deltaSeconds = Math.min(MAX_FRAME_DELTA_SECONDS, Math.max(0, (timestamp - lastDrawTimestamp) / 1000));
        options.module._bespoke_set_frame_delta(deltaSeconds);
        const started = performance.now();
        if (options.module._bespoke_render_if_needed() !== 0) {
          lastDrawTimestamp = timestamp;
          drawnCount += 1;
          options.onDraw?.(performance.now() - started);
        }
      }
    } catch (error) {
      // A trapped module is not safe to call again; stop instead of rethrowing every frame.
      animationFrameId = null;
      for (const cleanup of cleanups.splice(0)) cleanup();
      console.error('Render loop stopped:', error);
      options.onError?.(error);
      return;
    }
    hostFrameCount += 1;

    animationFrameId = requestAnimationFrame(renderFrame);
  };

  animationFrameId = requestAnimationFrame(renderFrame);

  return {
    stop: () => {
      if (animationFrameId !== null) {
        cancelAnimationFrame(animationFrameId);
        animationFrameId = null;
      }
      for (const cleanup of cleanups.splice(0)) cleanup();
    },
    getFrameCount: () => hostFrameCount,
    getDrawnCount: () => drawnCount,
    requestRedraw,
  };
}
