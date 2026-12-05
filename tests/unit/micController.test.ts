import assert from 'node:assert/strict';
import { describeMicError } from '../../src/audio/inputCapture.ts';
import { MicController } from '../../src/audio/micController.ts';
import type { InputCaptureHandle } from '../../src/audio/inputCapture.ts';

const named = (name: string, message = name) => Object.assign(new Error(message), { name });

// --- Each failure says what actually happened -------------------------------------------------------
assert.match(describeMicError(named('NotAllowedError')), /permission denied/i);
assert.match(describeMicError(named('PermissionDeniedError')), /permission denied/i);
assert.match(describeMicError(named('NotFoundError')), /No microphone found/);
assert.match(describeMicError(named('NotReadableError')), /another application/);
assert.match(describeMicError(named('OverconstrainedError')), /requested settings/);
assert.match(describeMicError(named('AbortError')), /interrupted/);
assert.match(describeMicError(named('SecurityError')), /HTTPS/);
assert.doesNotMatch(describeMicError(named('NotFoundError')), /permission/i, 'a missing device is not a permission problem');
assert.doesNotMatch(describeMicError(named('NotReadableError')), /permission/i);
assert.match(describeMicError(new Error('worklet load failed')), /^Mic failed: worklet load failed/);
assert.match(describeMicError('a string'), /^Mic failed: a string/);
assert.match(describeMicError(null), /^Mic failed/);
{
  // navigator.mediaDevices is undefined off a secure origin: getUserMedia throws a TypeError.
  const original = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
  Object.defineProperty(globalThis, 'navigator', { value: {}, configurable: true });
  assert.match(describeMicError(new TypeError('x is undefined')), /HTTPS/);
  Object.defineProperty(globalThis, 'navigator', { value: { mediaDevices: {} }, configurable: true });
  assert.match(describeMicError(new TypeError('bad constraint')), /^Mic failed: bad constraint/, 'a TypeError with a secure origin is not the HTTPS case');
  if (original) Object.defineProperty(globalThis, 'navigator', original);
}

// --- Controller ---------------------------------------------------------------------------------------
function harness() {
  const messages: string[] = [];
  const handles: Array<InputCaptureHandle & { stops: number }> = [];
  let release: (() => void) | null = null;
  let failWith: unknown = null;
  let gate: Promise<void> | null = null;
  const mic = new MicController({
    notify: (message) => messages.push(message),
    start: async () => {
      if (gate) await gate;
      if (failWith) throw failWith;
      let running = true;
      const handle = {
        stops: 0,
        running: () => running,
        stop() {
          running = false;
          this.stops++;
        },
      };
      handles.push(handle);
      return handle;
    },
  });
  return {
    mic,
    messages,
    handles,
    holdStart() {
      gate = new Promise<void>((resolve) => {
        release = resolve;
      });
    },
    finishStart() {
      release?.();
      gate = null;
    },
    failNext(error: unknown) {
      failWith = error;
    },
  };
}

// On, off, on.
{
  const h = harness();
  assert.equal(h.mic.state, 'off');
  await h.mic.toggle();
  assert.equal(h.mic.state, 'on');
  await h.mic.toggle();
  assert.equal(h.mic.state, 'off');
  assert.equal(h.handles[0].stops, 1);
  await h.mic.toggle();
  assert.equal(h.handles.length, 2);
  assert.deepEqual(h.messages, ['Mic input on', 'Mic input off', 'Mic input on']);
}

// A second click while the first is still opening does not open a second capture.
{
  const h = harness();
  h.holdStart();
  const first = h.mic.toggle();
  assert.equal(h.mic.state, 'starting');
  const second = h.mic.toggle();
  const third = h.mic.toggle();
  await Promise.all([second, third]);
  h.finishStart();
  await first;
  assert.equal(h.handles.length, 1, 'exactly one capture was opened');
  assert.equal(h.mic.state, 'on');
  assert.deepEqual(h.messages.filter((m) => /still starting/.test(m)).length, 2);
  await h.mic.toggle();
  assert.equal(h.handles[0].stops, 1, 'and it stops cleanly');
}

// Errors are classified, the button recovers, and a retry works.
{
  const h = harness();
  const error = console.error;
  console.error = () => undefined;
  try {
    h.failNext(named('NotFoundError'));
    await h.mic.toggle();
    assert.equal(h.mic.state, 'off');
    assert.match(h.messages.at(-1) ?? '', /No microphone found/);
    h.failNext(named('NotAllowedError'));
    await h.mic.toggle();
    assert.match(h.messages.at(-1) ?? '', /permission denied/i);
    h.failNext(null);
    await h.mic.toggle();
    assert.equal(h.mic.state, 'on', 'a failed start does not wedge the button');
  } finally {
    console.error = error;
  }
}

// Disposing while a start is in flight closes the stream that arrives late.
{
  const h = harness();
  h.holdStart();
  const pending = h.mic.toggle();
  h.mic.dispose();
  h.finishStart();
  await pending;
  assert.equal(h.handles.length, 1);
  assert.equal(h.handles[0].stops, 1, 'the late capture was stopped, not leaked');
  assert.equal(h.mic.state, 'off');
}

// A capture that ended by itself (device unplugged) reads as off, and the next click starts a new one.
{
  const h = harness();
  await h.mic.toggle();
  h.handles[0].stop();
  assert.equal(h.mic.state, 'off');
  await h.mic.toggle();
  assert.equal(h.handles.length, 2);
  assert.equal(h.mic.state, 'on');
}

console.log('micController tests passed');
