import assert from 'node:assert/strict';
import { formatGpuPassTimings, isGpuProfileRequested, readGpuPassTimings, type GpuProfileModule } from '../../src/gpuProfile.ts';

assert.equal(isGpuProfileRequested('?gpuProfile=1'), true);
assert.equal(isGpuProfileRequested('?renderTest=1&gpuProfile=true'), true);
assert.equal(isGpuProfileRequested('?gpuProfile=0'), false);
assert.equal(isGpuProfileRequested(''), false);

function fakeModule(state: number, table: Record<string, number>): GpuProfileModule {
  return {
    _bespoke_get_gpu_profiling_state: () => state,
    _bespoke_get_gpu_pass_timing: (pass, field) => table[`${pass}:${field}`] ?? 0,
  };
}

// No module yet: off, zeros.
{
  const timings = readGpuPassTimings(null);
  assert.equal(timings.state, 'off');
  assert.deepEqual(timings.main2d, { lastMs: 0, avgMs: 0, maxMs: 0, samples: 0 });
  assert.equal(formatGpuPassTimings(timings), 'gpu: profiling off');
}

// Active: pass 0 is the main 2D pass, pass 1 the analyzer FFT; fields are last/avg/max/samples.
{
  const timings = readGpuPassTimings(
    fakeModule(2, { '0:0': 0.5, '0:1': 0.4, '0:2': 1.25, '0:3': 12, '1:0': 0.1, '1:1': 0.1, '1:2': 0.2, '1:3': 3 }),
  );
  assert.equal(timings.state, 'active');
  assert.deepEqual(timings.main2d, { lastMs: 0.5, avgMs: 0.4, maxMs: 1.25, samples: 12 });
  assert.deepEqual(timings.analyzerFft, { lastMs: 0.1, avgMs: 0.1, maxMs: 0.2, samples: 3 });
  assert.equal(formatGpuPassTimings(timings), 'gpu 2d: 0.400ms (max 1.250, n=12) | fft: 0.100ms (max 0.200, n=3)');
}

// The C API's -1 (unknown pass/field) never leaks out as a negative time; an untimed pass shows "-".
{
  const timings = readGpuPassTimings(fakeModule(2, { '0:0': -1, '0:3': 0 }));
  assert.equal(timings.main2d.lastMs, 0);
  assert.equal(formatGpuPassTimings(timings), 'gpu 2d: - | fft: -');
}

assert.equal(formatGpuPassTimings(readGpuPassTimings(fakeModule(1, {}))), 'gpu: no timestamp-query on this adapter/backend');
