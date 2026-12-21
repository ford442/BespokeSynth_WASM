/**
 * GPU pass timings (`?gpuProfile=1`).
 *
 * With the flag, the WebGPU device is requested with `timestamp-query` when the adapter offers it,
 * and the main 2D render pass and the analyzer's FFT compute pass are timed on the GPU
 * (`GpuPassTimer` in C++). Without it the feature is never requested. WebGL2 reports
 * `unsupported`. Browsers quantize timestamps (Chrome to 100 µs unless WebGPU developer features
 * are on), so read the averages rather than a single frame.
 */

export type GpuProfilingState = 'off' | 'unsupported' | 'active';

export interface GpuPassStats {
  lastMs: number;
  /** Exponential moving average over roughly the last 16 timed frames. */
  avgMs: number;
  maxMs: number;
  /** Timed frames so far. Only drawn frames are timed, and an idle patch draws none. */
  samples: number;
}

export interface GpuPassTimings {
  state: GpuProfilingState;
  /** The frame's render pass: every 2D draw. */
  main2d: GpuPassStats;
  /** The analyzer's FFT compute pass; runs only while a live scope or spectrum is on screen. */
  analyzerFft: GpuPassStats;
}

/** The slice of the module this reads; kept narrow so unit tests can fake it. */
export interface GpuProfileModule {
  _bespoke_get_gpu_profiling_state(): number;
  _bespoke_get_gpu_pass_timing(pass: number, field: number): number;
}

/** Pass ids and stat fields of `bespoke_get_gpu_pass_timing` (GpuPass, gpuPassStatField). */
const PASS_MAIN_2D = 0;
const PASS_ANALYZER_FFT = 1;
const FIELD_LAST = 0;
const FIELD_AVG = 1;
const FIELD_MAX = 2;
const FIELD_SAMPLES = 3;

export function isGpuProfileRequested(search: string = typeof window === 'undefined' ? '' : window.location.search): boolean {
  const value = new URLSearchParams(search).get('gpuProfile');
  return value === '1' || value === 'true';
}

function profilingState(code: number): GpuProfilingState {
  if (code === 2) return 'active';
  if (code === 1) return 'unsupported';
  return 'off';
}

function readPass(module: GpuProfileModule, pass: number): GpuPassStats {
  const read = (field: number) => Math.max(0, module._bespoke_get_gpu_pass_timing(pass, field));
  return {
    lastMs: read(FIELD_LAST),
    avgMs: read(FIELD_AVG),
    maxMs: read(FIELD_MAX),
    samples: read(FIELD_SAMPLES),
  };
}

export function readGpuPassTimings(module: GpuProfileModule | null | undefined): GpuPassTimings {
  if (!module) {
    const empty = { lastMs: 0, avgMs: 0, maxMs: 0, samples: 0 };
    return { state: 'off', main2d: { ...empty }, analyzerFft: { ...empty } };
  }
  return {
    state: profilingState(module._bespoke_get_gpu_profiling_state()),
    main2d: readPass(module, PASS_MAIN_2D),
    analyzerFft: readPass(module, PASS_ANALYZER_FFT),
  };
}

function formatPass(name: string, stats: GpuPassStats): string {
  if (stats.samples === 0) return `${name}: -`;
  return `${name}: ${stats.avgMs.toFixed(3)}ms (max ${stats.maxMs.toFixed(3)}, n=${stats.samples})`;
}

/** One line for the HUD. */
export function formatGpuPassTimings(timings: GpuPassTimings): string {
  if (timings.state === 'off') return 'gpu: profiling off';
  if (timings.state === 'unsupported') return 'gpu: no timestamp-query on this adapter/backend';
  return `gpu ${formatPass('2d', timings.main2d)} | ${formatPass('fft', timings.analyzerFft)}`;
}
