import assert from 'node:assert/strict';
import { ASSUMED_SAMPLE_RATE, SharedAudioContext, createAudioContext } from '../../src/audio/sharedAudioContext.ts';

const g = globalThis as Record<string, unknown>;

class FakeContext {
  state: 'suspended' | 'running' | 'closed' = 'suspended';
  sampleRate = 44100;
  closeCalls = 0;
  close(): Promise<void> {
    this.closeCalls += 1;
    this.state = 'closed';
    return Promise.resolve();
  }
}

// Nothing is created until something asks, and asking twice yields the same context.
{
  const made: FakeContext[] = [];
  const shared = new SharedAudioContext(() => {
    const context = new FakeContext();
    made.push(context);
    return context as unknown as AudioContext;
  });
  assert.equal(made.length, 0, 'no AudioContext before a gesture');
  assert.equal(shared.peek(), null, 'peek never creates one');
  assert.equal(made.length, 0);
  assert.equal(shared.createdCount, 0);

  const seen: AudioContext[] = [];
  shared.onCreated((context) => seen.push(context));
  const first = shared.acquire();
  assert.equal(made.length, 1);
  assert.equal(seen.length, 1, 'listeners hear about the creation');
  assert.equal(shared.acquire(), first, 'every backend and the microphone share one context');
  assert.equal(shared.peek(), first);
  assert.equal(made.length, 1);
  assert.equal(shared.createdCount, 1);
  assert.equal(seen.length, 1, 'and it is announced once');

  // The browser closing it (not us) means the next gesture gets a fresh one.
  made[0].state = 'closed';
  assert.equal(shared.peek(), null, 'a closed context is not handed out');
  const second = shared.acquire();
  assert.notEqual(second, first);
  assert.equal(made.length, 2);
  assert.equal(shared.createdCount, 2);

  await shared.close();
  assert.equal(made[1].closeCalls, 1, 'shutdown closes the context');
  assert.equal(shared.peek(), null);
  await shared.close(); // idempotent
}

// A constructor that throws (no audio stack) leaves nothing behind and the error reaches the caller.
{
  let attempts = 0;
  const shared = new SharedAudioContext(() => {
    attempts += 1;
    throw new Error('no audio stack');
  });
  assert.throws(() => shared.acquire(), /no audio stack/);
  assert.equal(shared.peek(), null);
  assert.equal(shared.createdCount, 0);
  assert.throws(() => shared.acquire(), /no audio stack/);
  assert.equal(attempts, 2, 'a later gesture tries again');
}

// Capability check: reads the global, creates nothing.
{
  const saved = g.AudioContext;
  let constructed = 0;
  g.AudioContext = class {
    constructor() {
      constructed += 1;
    }
  };
  assert.equal(SharedAudioContext.supported(), true);
  assert.equal(constructed, 0, 'asking whether Web Audio exists does not create a context');
  delete g.AudioContext;
  assert.equal(SharedAudioContext.supported(), false);
  g.AudioContext = saved;
}

// All default context creation uses the same latency options.
{
  const saved = g.AudioContext;
  let options: AudioContextOptions | undefined;
  g.AudioContext = class {
    constructor(value?: AudioContextOptions) {
      options = value;
    }
  };
  createAudioContext();
  assert.deepEqual(options, { latencyHint: 'interactive' });
  options = undefined;
  new SharedAudioContext().acquire();
  assert.deepEqual(options, { latencyHint: 'interactive' });
  g.AudioContext = saved;
}

assert.equal(ASSUMED_SAMPLE_RATE, 48000, 'the assumed rate is the common device rate');

console.log('sharedAudioContext tests passed');
