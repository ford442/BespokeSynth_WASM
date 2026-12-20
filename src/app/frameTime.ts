/**
 * Measures how long drawn frames take on the main thread (the `bespoke_render_if_needed` call, which
 * builds the geometry and submits it to the GPU) and says when the low-power GPU is not keeping up.
 *
 * Only drawn frames count: an idle canvas draws nothing, so there is nothing to measure and nothing
 * to escalate. It is a CPU-side measure; a GPU that queues work without blocking shows up as a long
 * submit only once its queue backs up, which is the case that matters here.
 */

export interface FrameTimeStats {
  /** Drawn frames measured since the monitor started. */
  frames: number;
  /** Median and 95th percentile of the last window, in milliseconds. */
  p50Ms: number;
  p95Ms: number;
  /** The slowest frame seen. */
  maxMs: number;
}

export interface FrameTimeOptions {
  /** Drawn frames per measuring window. */
  windowSize?: number;
  /** A window whose 95th percentile exceeds this is slow (a third of a 60 Hz frame by default). */
  slowP95Ms?: number;
  /** Consecutive slow windows before `shouldEscalate` turns true. */
  slowWindows?: number;
}

export const DEFAULT_WINDOW_SIZE = 120;
export const DEFAULT_SLOW_P95_MS = 6;
export const DEFAULT_SLOW_WINDOWS = 3;

export class FrameTimeMonitor {
  private readonly windowSize: number;
  private readonly slowP95Ms: number;
  private readonly slowWindows: number;
  private window: number[] = [];
  private frames = 0;
  private maxMs = 0;
  private lastP50 = 0;
  private lastP95 = 0;
  private slowRun = 0;
  private escalated = false;

  constructor(options: FrameTimeOptions = {}) {
    this.windowSize = Math.max(8, options.windowSize ?? DEFAULT_WINDOW_SIZE);
    this.slowP95Ms = options.slowP95Ms ?? DEFAULT_SLOW_P95_MS;
    this.slowWindows = Math.max(1, options.slowWindows ?? DEFAULT_SLOW_WINDOWS);
  }

  /** One drawn frame took `ms`. */
  record(ms: number): void {
    if (!Number.isFinite(ms) || ms < 0) return;
    this.frames += 1;
    this.maxMs = Math.max(this.maxMs, ms);
    this.window.push(ms);
    if (this.window.length < this.windowSize) return;
    const sorted = [...this.window].sort((a, b) => a - b);
    this.window = [];
    this.lastP50 = sorted[Math.floor(sorted.length * 0.5)];
    this.lastP95 = sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * 0.95))];
    this.slowRun = this.lastP95 > this.slowP95Ms ? this.slowRun + 1 : 0;
  }

  /** True once, when `slowWindows` windows in a row were slow. */
  shouldEscalate(): boolean {
    if (this.escalated || this.slowRun < this.slowWindows) return false;
    this.escalated = true;
    return true;
  }

  stats(): FrameTimeStats {
    return { frames: this.frames, p50Ms: this.lastP50, p95Ms: this.lastP95, maxMs: this.maxMs };
  }
}
