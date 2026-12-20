import assert from 'node:assert/strict';
import { FrameTimeMonitor } from '../../src/app/frameTime.ts';
import { resolveGpuPowerPreference, setStoredGpuPreference, getStoredGpuPreference } from '../../src/gpuPower.ts';

const feed = (monitor: FrameTimeMonitor, ms: number, count: number) => {
  for (let i = 0; i < count; i++) monitor.record(ms);
};

// Fast frames never escalate, however long they run.
{
  const monitor = new FrameTimeMonitor({ windowSize: 20, slowP95Ms: 6, slowWindows: 3 });
  feed(monitor, 1.5, 400);
  assert.equal(monitor.shouldEscalate(), false);
  const stats = monitor.stats();
  assert.equal(stats.frames, 400);
  assert.equal(stats.p95Ms, 1.5);
  assert.equal(stats.maxMs, 1.5);
}

// Sustained slow windows escalate, once.
{
  const monitor = new FrameTimeMonitor({ windowSize: 20, slowP95Ms: 6, slowWindows: 3 });
  feed(monitor, 12, 40);
  assert.equal(monitor.shouldEscalate(), false, 'two slow windows are not enough');
  feed(monitor, 12, 20);
  assert.equal(monitor.shouldEscalate(), true, 'the third is');
  assert.equal(monitor.shouldEscalate(), false, 'and it is said only once');
  feed(monitor, 12, 100);
  assert.equal(monitor.shouldEscalate(), false);
}

// A fast window in between resets the run: a hitch is not a trend.
{
  const monitor = new FrameTimeMonitor({ windowSize: 20, slowP95Ms: 6, slowWindows: 3 });
  feed(monitor, 12, 40);
  feed(monitor, 1, 20);
  feed(monitor, 12, 40);
  assert.equal(monitor.shouldEscalate(), false);
}

// One slow frame in a window does not move the 95th percentile.
{
  const monitor = new FrameTimeMonitor({ windowSize: 100, slowP95Ms: 6, slowWindows: 1 });
  feed(monitor, 1, 99);
  monitor.record(80);
  assert.equal(monitor.shouldEscalate(), false);
  assert.equal(monitor.stats().maxMs, 80);
}

// Junk input is ignored.
{
  const monitor = new FrameTimeMonitor({ windowSize: 8 });
  monitor.record(Number.NaN);
  monitor.record(-3);
  monitor.record(Number.POSITIVE_INFINITY);
  assert.equal(monitor.stats().frames, 0);
}

// GPU preference: low power unless asked.
{
  const store = new Map<string, string>();
  const storage = {
    getItem: (key: string) => store.get(key) ?? null,
    setItem: (key: string, value: string) => void store.set(key, value),
  };
  assert.equal(resolveGpuPowerPreference('', storage), 'low', 'the default keeps the discrete GPU asleep');
  assert.equal(resolveGpuPowerPreference('?gpu=high', storage), 'high');
  assert.equal(resolveGpuPowerPreference('?gpu=HIGH', storage), 'high');
  assert.equal(resolveGpuPowerPreference('?gpu=nonsense', storage), 'low');
  setStoredGpuPreference('high', storage);
  assert.equal(getStoredGpuPreference(storage), 'high');
  assert.equal(resolveGpuPowerPreference('', storage), 'high', 'a stored choice applies');
  assert.equal(resolveGpuPowerPreference('?gpu=low', storage), 'low', 'the URL wins over storage');
  const broken = {
    getItem: () => {
      throw new Error('denied');
    },
  };
  assert.equal(resolveGpuPowerPreference('', broken), 'low', 'unreadable storage falls back to low');
}

console.log('frameTime tests passed');
