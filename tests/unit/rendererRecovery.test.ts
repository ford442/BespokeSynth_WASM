import assert from 'node:assert/strict';
import { test } from 'node:test';
import { REPEATED_DEVICE_LOSS_MS, recoveryAttempts, recoveryReason } from '../../src/app/rendererRecovery.ts';

const backends = (...args: Parameters<typeof recoveryAttempts>) => recoveryAttempts(...args).map((a) => a.backend);

void test('a lost WebGPU device gets one more WebGPU attempt before WebGL2', () => {
  assert.deepEqual(backends('webgpu', 5000, null), ['webgpu', 'webgl', 'webgl', 'webgl']);
  assert.equal(recoveryAttempts('webgpu', 5000, null)[0].delayMs, 0);
});

void test('a second loss within a minute goes straight to WebGL2', () => {
  assert.deepEqual(backends('webgpu', 5000 + REPEATED_DEVICE_LOSS_MS - 1, 5000), ['webgl', 'webgl', 'webgl']);
  assert.deepEqual(backends('webgpu', 5000 + REPEATED_DEVICE_LOSS_MS, 5000)[0], 'webgpu');
});

void test('a lost WebGL2 context is restored on WebGL2, with longer and longer waits', () => {
  assert.deepEqual(backends('webgl', 5000, null), ['webgl', 'webgl', 'webgl']);
  const delays = recoveryAttempts('webgl', 5000, null).map((a) => a.delayMs);
  assert.deepEqual(delays, [...delays].sort((a, b) => a - b));
});

void test('the reason says where the renderer ended up', () => {
  assert.match(recoveryReason('webgpu', 'webgpu'), /restored/);
  assert.match(recoveryReason('webgpu', 'webgl'), /switched to WebGL2/);
  assert.match(recoveryReason('webgl', 'webgl'), /WebGL2 context lost/);
});
