import assert from 'node:assert/strict';
import { sharedAudioContext } from '../../src/audio/sharedAudioContext.ts';
import { runAudioWorkletPoc } from '../../src/audio/workletPoc.ts';

const g = globalThis as Record<string, unknown>;
const saved = { window: g.window, AudioContext: g.AudioContext, AudioWorkletNode: g.AudioWorkletNode };
let failResume = false;
let closes = 0;
let disconnects = 0;
let stops = 0;

g.window = { location: { href: 'https://example.test/' } };
g.AudioContext = class {
  state = 'suspended';
  sampleRate = 48000;
  destination = {};
  audioWorklet = { addModule: () => Promise.resolve() };
  resume(): Promise<void> {
    return failResume ? Promise.reject(new Error('resume failed')) : Promise.resolve();
  }
  close(): Promise<void> {
    closes += 1;
    return Promise.resolve();
  }
};
g.AudioWorkletNode = class {
  port = {
    onmessage: null,
    postMessage: (message: { type: string }) => {
      if (message.type === 'stop') stops += 1;
    },
  };
  connect(): void {}
  disconnect(): void { disconnects += 1; }
};

const result = await runAudioWorkletPoc({ stallMs: 0, settleMs: 0 });
assert.equal(result.ok, true);
const context = sharedAudioContext.peek();
assert.ok(context);
assert.equal(closes, 0);
assert.equal(disconnects, 1);
assert.equal(stops, 1);

failResume = true;
const failed = await runAudioWorkletPoc({ stallMs: 0, settleMs: 0 });
assert.equal(failed.reason, 'resume failed');
assert.equal(sharedAudioContext.peek(), context);
assert.equal(closes, 0);
assert.equal(disconnects, 2);
assert.equal(stops, 2);

await sharedAudioContext.close();
assert.equal(closes, 1);
Object.assign(g, saved);
