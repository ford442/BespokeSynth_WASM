import assert from 'node:assert/strict';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth.d.ts';
import type { RecordingSource } from '../../src/audio/audioController.ts';
import type { LiveInstrument } from '../../src/app/liveInstrument.ts';

// The recorder uses window timers; Node has them on globalThis.
(globalThis as Record<string, unknown>).window ??= globalThis;
const { TakeRecorder } = await import('../../src/recording/takeRecorder.ts');
type TakeWriterPort = import('../../src/recording/takeRecorder.ts').TakeWriterPort;

interface Message {
  type: string;
  [key: string]: unknown;
}

/** Answers like takeWriter.worker.js: opened, done (with a take.json), aborted. */
class FakeWorker implements TakeWriterPort {
  onmessage: ((event: MessageEvent) => void) | null = null;
  onerror: ((event: ErrorEvent) => void) | null = null;
  messages: Message[] = [];
  terminated = false;
  failOpen = false;
  private open: Message | null = null;

  postMessage(message: unknown): void {
    const data = message as Message;
    this.messages.push(data);
    const reply = (payload: Message) =>
      setTimeout(() => this.onmessage?.({ data: payload } as MessageEvent), 0);
    if (data.type === 'open') {
      this.open = data;
      reply(this.failOpen ? { type: 'error', message: 'disk full' } : { type: 'opened' });
    } else if (data.type === 'finish') {
      const open = this.open!;
      const meta = open.meta as Record<string, unknown>;
      reply({
        type: 'done',
        take: { ...meta, ...(data.meta as object), id: open.takeId, sampleRate: open.sampleRate, frames: 4800, complete: true, extraFiles: [] },
      });
    } else if (data.type === 'abort') {
      reply({ type: 'aborted' });
    }
  }

  terminate(): void {
    this.terminated = true;
  }
}

function fakeModule(armed: unknown[]) {
  const heap = new Uint8Array(1 << 16);
  let next = 64;
  const calls = { active: [] as number[], taps: [] as number[][] };
  const strings = new Map<number, string>();
  const module = {
    HEAPU8: heap,
    _malloc: (bytes: number) => {
      const ptr = next;
      next += bytes + 8;
      return ptr;
    },
    _free: () => {},
    UTF8ToString: (ptr: number) => strings.get(ptr) ?? '',
    _bespoke_get_stem_armed_json: () => {
      strings.set(8, JSON.stringify(armed));
      return 8;
    },
    _bespoke_get_tempo: () => 100,
    _bespoke_set_recording_active: (on: number) => calls.active.push(on),
    _bespoke_set_stem_taps: (ptr: number, count: number) => {
      calls.taps.push(count > 0 ? Array.from(new Int32Array(heap.buffer, ptr, count)) : []);
      return count;
    },
  } as unknown as BespokeSynthModule;
  return { module, calls };
}

function fakeLive() {
  const live = {
    performance: null as ((bytes: number[], atMs: number) => void) | null,
    graph: null as ((bytes: number[], atMs: number) => void) | null,
    setPerformanceListener(listener: ((bytes: number[], atMs: number) => void) | null) {
      this.performance = listener;
    },
    graphNotes: {
      setCaptureListener(listener: ((bytes: number[], atMs: number) => void) | null) {
        live.graph = listener;
      },
    },
  };
  return live;
}

const tick = (ms = 5) => new Promise((resolve) => setTimeout(resolve, ms));

// Main-thread player: Rec plays, taps the player, arms the stems; Stop flushes, writes MIDI, saves.
{
  const { module, calls } = fakeModule([{ id: 4, type: 'oscillator', name: 'Lead' }]);
  const live = fakeLive();
  const worker = new FakeWorker();
  const taps: unknown[] = [];
  const source: RecordingSource = {
    kind: 'main',
    sampleRate: 48000,
    player: { setBlockTap: (tap: unknown) => taps.push(tap) } as unknown as Extract<RecordingSource, { kind: 'main' }>['player'],
  };
  const notes: string[] = [];
  const saved: unknown[] = [];
  let played = 0;
  let clock = 0;
  const recorder = new TakeRecorder({
    getModule: () => module,
    play: async () => {
      played += 1;
    },
    recordingSource: () => source,
    live: live as unknown as LiveInstrument,
    notify: (message) => notes.push(message),
    onTakeSaved: (take) => saved.push(take),
    createWorker: () => worker,
    now: () => clock,
  });
  const states: string[] = [];
  recorder.onChange(() => states.push(recorder.state));

  assert.equal(await recorder.start(), true);
  assert.equal(played, 1, 'Rec presses Play');
  assert.equal(recorder.state, 'recording');
  assert.deepEqual(states.slice(0, 2), ['starting', 'recording']);
  const open = worker.messages[0];
  assert.equal(open.type, 'open');
  assert.equal(open.width, 4, 'master + one stem');
  assert.deepEqual(open.files, [{ name: 'master.wav' }, { name: 'stem-4-lead.wav' }]);
  assert.equal(open.ring, undefined, 'no ring: the main thread posts chunks');
  assert.deepEqual(calls.taps, [[4]], 'the armed module is tapped');
  assert.deepEqual(calls.active, [1], 'the canvas shows the stems recording');
  assert.equal(taps.length, 1);
  assert.ok(live.performance && live.graph, 'MIDI capture listens');
  assert.equal(await recorder.start(), false, 'one take at a time');

  clock = 250;
  live.performance([0x90, 60, 100], 250);
  live.graph([0x99, 36, 90], 300);
  clock = 1000;
  const take = await recorder.stop();
  assert.equal(recorder.state, 'idle');
  assert.equal(taps.at(-1), null, 'the tap is removed');
  assert.deepEqual(calls.taps.at(-1), [], 'stems untapped');
  assert.deepEqual(calls.active, [1, 0]);
  assert.equal(live.performance, null);
  assert.equal(live.graph, null);
  const types = worker.messages.map((m) => m.type);
  assert.deepEqual(types, ['open', 'file', 'finish']);
  assert.equal(worker.messages[1].name, 'take.mid');
  assert.deepEqual(worker.messages[2].meta, { midiNotes: 2 });
  assert.equal(worker.messages[2].frames, 0, 'what the tap took');
  assert.ok(take);
  assert.equal(take.seconds, 0.1);
  assert.equal(take.files.length, 2);
  assert.equal(worker.terminated, true);
  assert.equal(saved.length, 1);
  assert.match(notes.at(-1) ?? '', /^Saved Take/);
}

// No AudioWorklet backend (SDL2): Rec says so and records nothing.
{
  const { module } = fakeModule([]);
  const notes: string[] = [];
  let created = 0;
  const recorder = new TakeRecorder({
    getModule: () => module,
    play: async () => {},
    recordingSource: () => null,
    live: fakeLive() as unknown as LiveInstrument,
    notify: (message) => notes.push(message),
    createWorker: () => {
      created += 1;
      return new FakeWorker();
    },
  });
  assert.equal(await recorder.start(), false);
  assert.equal(recorder.state, 'idle');
  assert.match(recorder.lastErrorMessage() ?? '', /AudioWorklet/);
  assert.equal(created, 0);
  assert.match(notes.at(-1) ?? '', /Recording failed/);
}

// The engine refuses the tap: the opened take is deleted again and nothing stays armed.
{
  const { module, calls } = fakeModule([{ id: 2, type: 'gain', name: 'Gain' }]);
  const worker = new FakeWorker();
  const engine = {
    startRecording: async () => Promise.reject(new Error('the engine could not tap every armed stem')),
    stopRecording: async () => null,
  };
  const recorder = new TakeRecorder({
    getModule: () => module,
    play: async () => {},
    recordingSource: () => ({ kind: 'engine', sampleRate: 48000, engine } as unknown as RecordingSource),
    live: fakeLive() as unknown as LiveInstrument,
    notify: () => {},
    createWorker: () => worker,
  });
  assert.equal(await recorder.start(), false);
  assert.ok(worker.messages[0].ring instanceof SharedArrayBuffer, 'the engine writes into a ring');
  assert.equal(worker.messages[0].width, 4);
  await tick();
  assert.deepEqual(
    worker.messages.map((m) => m.type),
    ['open', 'abort'],
  );
  assert.equal(worker.terminated, true);
  assert.deepEqual(calls.active, [0]);
  assert.match(recorder.lastErrorMessage() ?? '', /tap every armed stem/);
}

// The writer cannot open the take: start fails with its reason.
{
  const { module } = fakeModule([]);
  const worker = new FakeWorker();
  worker.failOpen = true;
  const recorder = new TakeRecorder({
    getModule: () => module,
    play: async () => {},
    recordingSource: () => ({ kind: 'main', sampleRate: 44100, player: { setBlockTap: () => {} } } as unknown as RecordingSource),
    live: fakeLive() as unknown as LiveInstrument,
    notify: () => {},
    createWorker: () => worker,
  });
  assert.equal(await recorder.start(), false);
  assert.match(recorder.lastErrorMessage() ?? '', /disk full/);
}

// The source goes away mid-take (the player stopped, the engine died): the take ends and is saved.
{
  const { module } = fakeModule([]);
  const worker = new FakeWorker();
  let source: RecordingSource | null = {
    kind: 'main',
    sampleRate: 48000,
    player: { setBlockTap: () => {} },
  } as unknown as RecordingSource;
  const saved: unknown[] = [];
  const recorder = new TakeRecorder({
    getModule: () => module,
    play: async () => {},
    recordingSource: () => source,
    live: fakeLive() as unknown as LiveInstrument,
    notify: () => {},
    onTakeSaved: (take) => saved.push(take),
    createWorker: () => worker,
  });
  assert.equal(await recorder.start(), true);
  source = null;
  for (let i = 0; i < 100 && saved.length === 0; i += 1) await tick(10);
  assert.equal(saved.length, 1);
  assert.equal(recorder.state, 'idle');
}

console.log('takeRecorder.test.ts passed');
