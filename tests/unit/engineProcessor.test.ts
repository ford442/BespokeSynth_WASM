import assert from 'node:assert/strict';
import {
  CLIP_RECORD_WORDS,
  CLIP_RING_WORDS,
  CLOCK_BEAT,
  CLOCK_BPM,
  CLOCK_CLOSED,
  CLOCK_FRAME_END,
  CLOCK_SAMPLE_RATE,
  CLOCK_SEQ,
  EVENT_NOTE,
  EVENT_RING_WORDS,
  EVENT_SCRIPT_DIRECT_NOTE,
  EVENT_SCRIPT_CLEAR,
  EVENT_WORDS,
  INPUT_RING_WORDS,
  MIDI_OUT_RING_WORDS,
  MIDI_OUT_WORDS,
  RING_DROPPED,
  RING_READ,
  RING_WRITE,
  SCRIPT_NOTE_ON,
  SCRIPT_NOTE_TIMED,
  SLOT_BEAT,
  SLOT_BPM,
  SLOT_CALLBACK_COUNT,
  SLOT_PLAYING,
  SLOT_SNAPSHOT_COUNT,
  STATUS_DOUBLES,
  STATUS_SLOT_COUNT,
  ST_INPUT_ACTIVE,
  ST_MIDI_CAPTURE,
  ST_PEAK_L,
  ST_PEAK_R,
  ST_READY,
  ST_SEQ,
  createAnalysisRing,
  createRecordRing,
  createSabRing,
  createScriptChannel,
  createStatusBlock,
  createTapShare,
  floatBits,
  readAnalysisRing,
  readScriptClock,
  ringDrainWords,
  ringPushRecord,
  takePeak,
} from '../../src/audio/engineShared.ts';

// wasm/audio_worklet/engineProcessor.js is appended to the engine's Emscripten glue in the
// build; here it runs alone against a JS stand-in for createBespokeAudioEngine.

/**
 * Exposes only what BespokeSynthWASM_audio exports at runtime (HEAP8, HEAPU8, HEAPF32,
 * UTF8ToString). Growth swaps in a new ArrayBuffer, as -sGROWABLE_ARRAYBUFFERS=0 does.
 */
class FakeEngine {
  HEAP8 = new Int8Array(0);
  HEAPU8 = new Uint8Array(0);
  HEAPF32 = new Float32Array(0);
  private top = 1024;
  private errorPtr = 0;
  blocks = 0;
  initRate = 0;
  inputActive = 0;
  midiCapture = 0;
  snapshots: Array<{ length: number; first: number; reset: number }> = [];
  noteClips: number[][] = [];
  samples: Array<{ id: number; channels: number; frames: number; rate: number; pcm: number[]; generation: number }> =
    [];
  evicted: number[] = [];
  events: number[][] = [];
  input: number[] = [];
  /** Records of MIDI_OUT_WORDS words. */
  pendingMidi: number[][] = [];
  /** First word of each waiting record of CLIP_RECORD_WORDS words; the others count up from it. */
  pendingClips: number[] = [];
  clipDrains: number[] = [];
  blockFrames: number[] = [];
  statusCount = 0;

  constructor() {
    this.grow(1 << 16);
  }

  private grow(bytes: number): void {
    const next = new ArrayBuffer(bytes);
    new Uint8Array(next).set(this.HEAPU8);
    this.HEAP8 = new Int8Array(next);
    this.HEAPU8 = new Uint8Array(next);
    this.HEAPF32 = new Float32Array(next);
  }

  failMalloc = false;

  _malloc(bytes: number): number {
    if (this.failMalloc) return 0;
    const ptr = (this.top + 15) & ~15;
    this.top = ptr + bytes;
    if (this.top > this.HEAPU8.length) this.grow(this.top * 2);
    return ptr;
  }

  _free(): void {}

  UTF8ToString(ptr: number): string {
    let end = ptr;
    while (this.HEAPU8[end]) end += 1;
    return new TextDecoder().decode(this.HEAPU8.slice(ptr, end));
  }

  _bespoke_audio_wire_abi(): number {
    return 77;
  }

  _bespoke_audio_init(rate: number): number {
    this.initRate = rate;
    return 0;
  }

  _bespoke_audio_apply_snapshot(ptr: number, length: number, reset: number): number {
    const first = this.HEAPU8[ptr];
    if (first === 0xee) return -1;
    this.snapshots.push({ length, first, reset });
    return 0;
  }

  _bespoke_audio_apply_note_clip(ptr: number, length: number): number {
    if (this.HEAPU8[ptr] === 0xee) return -1;
    this.noteClips.push(Array.from(this.HEAPU8.subarray(ptr, ptr + length)));
    return 0;
  }

  _bespoke_audio_last_error(): number {
    if (!this.errorPtr) {
      const text = new TextEncoder().encode('bad snapshot\0');
      this.errorPtr = this._malloc(text.length);
      this.HEAPU8.set(text, this.errorPtr);
    }
    return this.errorPtr;
  }

  _bespoke_audio_adopt_sample(
    id: number,
    channels: number,
    frames: number,
    rate: number,
    ptr: number,
    generation: number,
  ): number {
    const pcm = Array.from(new Float32Array(this.HEAPU8.buffer, ptr, channels * frames));
    this.samples.push({ id, channels, frames, rate, pcm, generation });
    return 0;
  }

  /** Chunked transfers in progress, as bespoke_audio_begin_sample / _append_sample keep them. */
  incoming = new Map<number, { channels: number; frames: number; rate: number; generation: number; pcm: number[] }>();

  _bespoke_audio_begin_sample(id: number, channels: number, frames: number, rate: number, generation: number): number {
    if (id < 0 || channels < 1 || channels > 2 || frames <= 0) return -1;
    this.incoming.set(id, { channels, frames, rate, generation, pcm: [] });
    return 0;
  }

  _bespoke_audio_append_sample(id: number, generation: number, ptr: number, count: number): number {
    const t = this.incoming.get(id);
    if (!t || t.generation !== generation || t.pcm.length + count > t.channels * t.frames) return -1;
    t.pcm.push(...new Float32Array(this.HEAPU8.buffer, ptr, count));
    const remaining = t.channels * t.frames - t.pcm.length;
    if (remaining === 0) {
      this.incoming.delete(id);
      this.samples.push({ id, channels: t.channels, frames: t.frames, rate: t.rate, pcm: t.pcm, generation });
    }
    return remaining;
  }

  _bespoke_audio_evict_sample(id: number): void {
    this.incoming.delete(id);
    this.evicted.push(id);
  }

  _bespoke_audio_apply_events(ptr: number, count: number): void {
    const words = new Int32Array(this.HEAPU8.buffer, ptr, count * EVENT_WORDS);
    for (let i = 0; i < count; i += 1) this.events.push(Array.from(words.subarray(i * 4, i * 4 + 4)));
  }

  _bespoke_audio_push_input(ptr: number, count: number): void {
    this.input.push(...new Float32Array(this.HEAPU8.buffer, ptr, count));
  }

  _bespoke_audio_set_input_active(active: number): void {
    this.inputActive = active;
  }

  _bespoke_audio_set_midi_out_capture(enabled: number): void {
    this.midiCapture = enabled;
  }

  /** L = block number, R = -block number: a stale heap view shows up as an old block. */
  _bespoke_audio_process(left: number, right: number, frames: number, blockFrame: number): void {
    this.blocks += 1;
    this.blockFrames.push(blockFrame);
    new Float32Array(this.HEAPU8.buffer, left, frames).fill(this.blocks);
    new Float32Array(this.HEAPU8.buffer, right, frames).fill(-this.blocks);
    this.fillStems(frames);
  }

  /** Stem taps (AudioGraphEngine::setStemTaps): stem s, channel c holds 100 * (s + 1) + c after a block. */
  stemTaps: number[] = [];
  private stemPtr = 0;

  _bespoke_audio_set_stem_taps(ptr: number, count: number): number {
    this.stemTaps = count > 0 ? Array.from(new Int32Array(this.HEAPU8.buffer, ptr, count)) : [];
    if (count > 0 && !this.stemPtr) this.stemPtr = this._malloc(8 * 2 * 2048 * 4);
    return this.stemTaps.length;
  }

  _bespoke_audio_stem_buffer(stem: number, channel: number): number {
    if (stem < 0 || stem >= this.stemTaps.length || channel < 0 || channel > 1) return 0;
    return this.stemPtr + (stem * 2 + channel) * 2048 * 4;
  }

  private fillStems(frames: number): void {
    for (let s = 0; s < this.stemTaps.length; s += 1) {
      for (let c = 0; c < 2; c += 1) {
        new Float32Array(this.HEAPU8.buffer, this._bespoke_audio_stem_buffer(s, c), frames).fill(100 * (s + 1) + c);
      }
    }
  }

  /** Signal taps: a 16-byte header then 8 bytes a watch; the first slot byte is the block count. */
  signalWatches: number[] = [];
  signalPtr = 0;

  _bespoke_audio_set_signal_watches(ptr: number, count: number): number {
    this.signalWatches = count > 0 ? Array.from(new Int32Array(this.HEAPU8.buffer, ptr, count * 2)) : [];
    if (!this.signalPtr) this.signalPtr = this._malloc(16 + 64 * 8);
    return count;
  }

  _bespoke_audio_signal_bus(): number {
    if (this.signalPtr) this.HEAPU8[this.signalPtr + 16] = this.blocks & 0xff;
    return this.signalPtr;
  }

  _bespoke_audio_signal_used_bytes(): number {
    return this.signalPtr ? 16 + (this.signalWatches.length / 2) * 8 : 0;
  }

  /** Where the fake's module taps are; 0 while nothing is watched. */
  tapPtr = 0;

  _bespoke_audio_tap_bus(): number {
    return this.tapPtr;
  }

  _bespoke_audio_drain_midi_out(ptr: number, max: number): number {
    const batch = this.pendingMidi.splice(0, max);
    new Int32Array(this.HEAPU8.buffer, ptr, batch.length * MIDI_OUT_WORDS).set(batch.flat());
    return batch.length;
  }

  _bespoke_audio_drain_clip_records(ptr: number, max: number): number {
    this.clipDrains.push(max);
    const batch = this.pendingClips.splice(0, max);
    const words = batch.flatMap((first) => Array.from({ length: CLIP_RECORD_WORDS }, (_, i) => first + i));
    new Int32Array(this.HEAPU8.buffer, ptr, words.length).set(words);
    return batch.length;
  }

  _bespoke_audio_read_status(ptr: number, count: number): void {
    const status = new Float64Array(this.HEAPU8.buffer, ptr, count);
    status.fill(0);
    this.statusCount = count;
    status[SLOT_BEAT] = this.blocks / 4;
    status[1] = this.blocks;
    status[10] = 0.5; // peak L
    status[11] = 0.25; // peak R
    status[13] = this.snapshots.length;
    status[SLOT_BPM] = 128;
    status[SLOT_PLAYING] = 1;
    status[count - 1] = 77; // the last histogram bucket
  }
}

interface PortStub {
  posted: Array<{ type: string; message?: string; abi?: number }>;
  onmessage: ((event: { data: unknown }) => void) | null;
  postMessage(message: unknown): void;
}
type Processor = { port: PortStub; process(inputs: Float32Array[][], outputs: Float32Array[][]): boolean };
type ProcessorCtor = new (options: { processorOptions: Record<string, unknown> }) => Processor;

const registered = new Map<string, ProcessorCtor>();
const g = globalThis as Record<string, unknown>;
g.sampleRate = 48000;
g.currentFrame = 0;
g.AudioWorkletProcessor = class {
  port: PortStub = {
    posted: [],
    onmessage: null,
    postMessage(message) {
      this.posted.push(message as PortStub['posted'][number]);
    },
  };
};
g.registerProcessor = (name: string, ctor: ProcessorCtor) => registered.set(name, ctor);
let fake = new FakeEngine();
g.createBespokeAudioEngine = (options: { instantiateWasm?: unknown }) => {
  assert.equal(typeof options.instantiateWasm, 'function', 'the worklet supplies its own instantiateWasm (no fetch)');
  return Promise.resolve(fake);
};

await import('../../wasm/audio_worklet/engineProcessor.js');
const Engine = registered.get('bespoke-audio-engine');
assert.ok(Engine, 'registers bespoke-audio-engine');

const tick = () => new Promise((resolve) => setTimeout(resolve, 0));
const QUANTUM = 128;
const quantum = (): Float32Array[][] => [[new Float32Array(QUANTUM).fill(9), new Float32Array(QUANTUM).fill(9)]];
/** Runs one quantum the way the AudioWorklet does: currentFrame, then process(), then the clock moves on. */
const render = (target: Processor, outputs: Float32Array[][] = quantum()) => {
  const result = target.process([], outputs);
  g.currentFrame = (g.currentFrame as number) + QUANTUM;
  return result;
};

function makeShared() {
  return {
    events: createSabRing(EVENT_RING_WORDS),
    input: createSabRing(INPUT_RING_WORDS),
    midiOut: createSabRing(MIDI_OUT_RING_WORDS),
    clips: createSabRing(CLIP_RING_WORDS),
    analysis: createAnalysisRing(),
    status: createStatusBlock(),
  };
}

function makeProcessor(shared: ReturnType<typeof makeShared>, wireAbi = 77): Processor {
  return new Engine!({
    processorOptions: {
      wasmModule: {},
      wireAbi,
      events: shared.events.sab,
      input: shared.input.sab,
      midiOut: shared.midiOut.sab,
      clips: shared.clips.sab,
      analysis: shared.analysis.sab,
      status: shared.status.sab,
    },
  });
}

// Startup: messages that arrive before the engine is ready are replayed, output stays silent meanwhile.
const shared = makeShared();
const proc = makeProcessor(shared);
const chunk = (id: number, generation: number, frames: number, offset: number, pcm: number[]) => ({
  data: { type: 'sampleChunk', id, generation, channels: 1, frames, rate: 44100, offset, pcm: new Float32Array(pcm) },
});
proc.port.onmessage?.(chunk(3, 9, 4, 0, [1, 2, 3, 4]));
proc.port.onmessage?.({ data: { type: 'snapshot', bytes: new Uint8Array([5, 6, 7]).buffer, reset: true } });
let out = quantum()[0];
assert.equal(render(proc, [out]), true);
assert.ok(out[0].every((v) => v === 0) && out[1].every((v) => v === 0), 'silent until ready');
await tick();
assert.equal(Atomics.load(shared.status.ints, ST_READY), 1, 'ready flag');
assert.deepEqual(proc.port.posted.at(-1), { type: 'ready', abi: 77 });
assert.deepEqual(
  proc.port.posted.find((m) => m.type === 'sampleAck'),
  { type: 'sampleAck', id: 3, generation: 9, remaining: 0 },
  'the replayed chunk is acknowledged',
);
assert.equal(fake.initRate, 48000, 'engine initialized at the context rate');
assert.deepEqual(
  fake.samples,
  [{ id: 3, channels: 1, frames: 4, rate: 44100, pcm: [1, 2, 3, 4], generation: 9 }],
  'queued sample replayed with its generation',
);
assert.deepEqual(fake.snapshots, [{ length: 3, first: 5, reset: 1 }], 'queued snapshot replayed after the sample');
proc.port.onmessage?.({ data: { type: 'evictSample', id: 3 } });
assert.deepEqual(fake.evicted, [3], 'an eviction from the UI module drops the engine copy');

// A long sample arrives in chunks, each acknowledged with what is still expected.
{
  const before = fake.samples.length;
  proc.port.onmessage?.(chunk(4, 2, 6, 0, [1, 2, 3]));
  assert.deepEqual(proc.port.posted.at(-1), { type: 'sampleAck', id: 4, generation: 2, remaining: 3 });
  assert.equal(fake.samples.length, before, 'not adopted until the last chunk');
  proc.port.onmessage?.(chunk(4, 2, 6, 3, [4, 5, 6]));
  assert.deepEqual(proc.port.posted.at(-1), { type: 'sampleAck', id: 4, generation: 2, remaining: 0 });
  assert.deepEqual(fake.samples.at(-1)?.pcm, [1, 2, 3, 4, 5, 6], 'chunks join in order');
  proc.port.onmessage?.(chunk(5, 1, 6, 0, [1, 2, 3]));
  proc.port.onmessage?.({ data: { type: 'evictSample', id: 5 } });
  proc.port.onmessage?.(chunk(5, 1, 6, 3, [4, 5, 6]));
  assert.deepEqual(proc.port.posted.at(-1), { type: 'sampleAck', id: 5, generation: 1, remaining: -1 }, 'an evicted transfer stops');
  assert.equal(fake.samples.length, before + 1, 'only the complete sample was adopted');
}

// One quantum: events and mic samples in, stereo out, scope samples and status published.
assert.ok(ringPushRecord(shared.events, EVENT_NOTE, 60 | (1 << 12), floatBits(1), 0));
const inputHeader = shared.input.header;
for (let i = 0; i < 5; i += 1) shared.input.floats[i] = i / 10;
Atomics.store(inputHeader, RING_WRITE, 5);
Atomics.store(shared.status.ints, ST_INPUT_ACTIVE, 1);
out = quantum()[0];
render(proc, [out]);
assert.deepEqual(fake.events, [[EVENT_NOTE, 60 | (1 << 12), floatBits(1), 0]], 'note record reaches the engine');
assert.equal(Atomics.load(shared.events.header, RING_READ), 4, 'event ring consumed');
assert.deepEqual(
  fake.input.map((v) => Math.round(v * 10)),
  [0, 1, 2, 3, 4],
  'mic samples reach the engine',
);
assert.equal(fake.inputActive, 1, 'input-active flag follows the status block');
assert.ok(out[0].every((v) => v === 1) && out[1].every((v) => v === -1), 'engine output copied to both channels');
const scope = new Float32Array(4096);
let { total, count } = readAnalysisRing(shared.analysis, 0, scope);
assert.equal(count, QUANTUM, 'one quantum of scope samples');
assert.ok(
  scope.subarray(0, count).every((v) => v === 0),
  'scope carries the mid (L+R)/2',
);
assert.equal(shared.status.doubles[SLOT_CALLBACK_COUNT], 1);
assert.equal(shared.status.doubles[SLOT_SNAPSHOT_COUNT], 1);
assert.equal(takePeak(shared.status, ST_PEAK_L), 0.5);
assert.equal(takePeak(shared.status, ST_PEAK_R), 0.25);
assert.equal(takePeak(shared.status, ST_PEAK_L), 0, 'peaks are taken');
assert.equal(Atomics.load(shared.status.ints, ST_SEQ), 1);
assert.deepEqual(fake.blockFrames, [QUANTUM], 'blocks render on the AudioContext frame clock (currentFrame)');
assert.ok(STATUS_DOUBLES >= STATUS_SLOT_COUNT, 'the status block holds every engine slot');
assert.equal(fake.statusCount, STATUS_SLOT_COUNT);
assert.equal(shared.status.doubles[STATUS_SLOT_COUNT - 1], 77, 'the whole block-time histogram is published');

// MIDI out only drains while the host asks for it.
fake.pendingMidi = [
  [11, 1, 2, 3],
  [12, 4, 5, 6],
  [13, 7, 8, 9],
];
render(proc, [quantum()[0]]);
const midi = new Int32Array(64);
assert.equal(ringDrainWords(shared.midiOut, midi), 0, 'no capture: notes stay in the engine');
Atomics.store(shared.status.ints, ST_MIDI_CAPTURE, 1);
render(proc, [quantum()[0]]);
assert.equal(fake.midiCapture, 1);
assert.deepEqual(Array.from(midi.subarray(0, ringDrainWords(shared.midiOut, midi))), [
  ...[11, 1, 2, 3],
  ...[12, 4, 5, 6],
  ...[13, 7, 8, 9],
]);

// A big snapshot grows the heap; the next quantum must render through fresh views.
const big = new Uint8Array(200_000).fill(1);
proc.port.onmessage?.({ data: { type: 'snapshot', bytes: big.buffer, reset: false } });
assert.equal(fake.snapshots.at(-1)?.length, 200_000);
out = quantum()[0];
render(proc, [out]);
assert.ok(
  out[0].every((v) => v === fake.blocks),
  'output follows heap growth',
);
({ total, count } = readAnalysisRing(shared.analysis, total, scope));
assert.equal(count, QUANTUM * 3);

// A full ring drops whole records: the host never reads half of one.
{
  const records = MIDI_OUT_RING_WORDS / MIDI_OUT_WORDS;
  fake.pendingMidi = Array.from({ length: records + 5 }, (_, i) => [i, i, i, i]);
  for (let i = 0; i < 4; i += 1) render(proc, [quantum()[0]]);
  const all = new Int32Array(MIDI_OUT_RING_WORDS);
  const words = ringDrainWords(shared.midiOut, all);
  assert.equal(words, (records - 1) * MIDI_OUT_WORDS);
  assert.deepEqual(Array.from(all.subarray(words - MIDI_OUT_WORDS, words)), Array(4).fill(records - 2));
}

// A rejected snapshot is reported with the engine's reason and keeps the engine running.
proc.port.onmessage?.({ data: { type: 'snapshot', bytes: new Uint8Array([0xee]).buffer, reset: false } });
assert.deepEqual(proc.port.posted.at(-1), { type: 'error', message: 'bad snapshot' });
assert.equal(render(proc, [quantum()[0]]), true);

// Recorded notes cross in order, and a ring nobody reads leaves the rest in the engine.
{
  const records = CLIP_RING_WORDS / CLIP_RECORD_WORDS;
  const all = new Int32Array(CLIP_RING_WORDS);
  fake.pendingClips = [1000, 2000];
  render(proc, [quantum()[0]]);
  assert.equal(ringDrainWords(shared.clips, all), 2 * CLIP_RECORD_WORDS);
  assert.deepEqual([all[0], all[CLIP_RECORD_WORDS - 1], all[CLIP_RECORD_WORDS]], [1000, 1011, 2000]);
  fake.pendingClips = Array.from({ length: records + 40 }, (_, i) => i * 100);
  fake.clipDrains = [];
  for (let i = 0; i < 40; i += 1) render(proc, [quantum()[0]]);
  assert.equal(fake.pendingClips.length, 41, 'the ring is full');
  assert.ok(Math.max(...fake.clipDrains) <= 32, 'a few in each quantum');
  const words = ringDrainWords(shared.clips, all);
  assert.equal(words, (records - 1) * CLIP_RECORD_WORDS);
  render(proc, [quantum()[0]]);
  render(proc, [quantum()[0]]);
  assert.equal(ringDrainWords(shared.clips, all), 41 * CLIP_RECORD_WORDS);
  assert.equal(all[0], (records - 1) * 100, 'and goes on where it stopped');
}

// A clip edit goes to the engine on its own: no snapshot is applied for it. A refused one is reported.
{
  const before = fake.snapshots.length;
  proc.port.onmessage?.({ data: { type: 'noteClip', bytes: new Uint8Array([3, 1, 4, 1, 5]).buffer } });
  assert.deepEqual(fake.noteClips, [[3, 1, 4, 1, 5]]);
  assert.equal(fake.snapshots.length, before);
  const posted = proc.port.posted.length;
  proc.port.onmessage?.({ data: { type: 'noteClip', bytes: new Uint8Array([0xee]).buffer } });
  assert.deepEqual(proc.port.posted.slice(posted), [{ type: 'error', message: 'bad snapshot' }]);
  assert.equal(fake.noteClips.length, 1);
  assert.equal(render(proc, [quantum()[0]]), true);
}

// A failed _malloc (0) must be reported, never written to address 0.
{
  fake.failMalloc = true;
  const before = fake.snapshots.length;
  const sampleCount = fake.samples.length;
  fake.HEAPU8[0] = 0x5a;
  proc.port.onmessage?.({ data: { type: 'snapshot', bytes: new Uint8Array(1_000_000).buffer, reset: false } });
  assert.equal(fake.snapshots.length, before, 'no snapshot applied without staging memory');
  assert.equal(proc.port.posted.at(-1)?.type, 'error');
  proc.port.onmessage?.({ data: { type: 'noteClip', bytes: new Uint8Array(1_000_000).buffer } });
  assert.equal(fake.noteClips.length, 1, 'no clip applied without staging memory');
  proc.port.onmessage?.(chunk(9, 1, 1 << 20, 0, Array.from({ length: 1 << 17 }, () => 0)));
  assert.equal(fake.samples.length, sampleCount, 'no sample adopted without memory');
  assert.ok(
    proc.port.posted.some((m) => m.type === 'error'),
    'the failed chunk staging is reported',
  );
  assert.deepEqual(proc.port.posted.at(-1), { type: 'sampleAck', id: 9, generation: 1, remaining: -1 });
  assert.equal(fake.HEAPU8[0], 0x5a, 'address 0 untouched');
  fake.failMalloc = false;
  assert.equal(render(proc, [quantum()[0]]), true, 'engine keeps running after OOM');
}

// Mono destination: only the left channel exists.
const mono = [new Float32Array(QUANTUM)];
render(proc, [mono]);
assert.ok(
  mono[0].every((v) => v === fake.blocks),
  'mono output gets the left channel',
);

// Script channels: a worker's records go straight to the engine, stamped with the registered module.
{
  const channel = createScriptChannel();
  const events = fake.events.length;
  proc.port.onmessage?.({ data: { type: 'scriptChannel', moduleId: 42, ring: channel.ring.sab, clock: channel.clock.sab } });
  assert.equal(readScriptClock(channel.clock), null, 'no clock before the first quantum');
  const frame = (g.currentFrame as number) + 300;
  // The worker's own record format; word 3 is ignored (it cannot pick the module).
  assert.ok(ringPushRecord(channel.ring, 64 | SCRIPT_NOTE_ON | SCRIPT_NOTE_TIMED, floatBits(0.5), frame, 999));
  assert.ok(ringPushRecord(channel.ring, 64, 0, 0, 0));
  // ScriptClear on the main ring in the same quantum lands after the script's own notes.
  assert.ok(ringPushRecord(shared.events, EVENT_SCRIPT_CLEAR, 42, 0, 0));
  const start = g.currentFrame as number;
  render(proc);
  assert.deepEqual(
    fake.events.slice(events),
    [
      [EVENT_SCRIPT_DIRECT_NOTE, 43 | (64 << 20) | (1 << 27) | (1 << 28), floatBits(0.5), frame],
      [EVENT_SCRIPT_DIRECT_NOTE, 43 | (64 << 20), 0, 0],
      [EVENT_SCRIPT_CLEAR, 42, 0, 0],
    ],
    'script records become ScriptDirectNote events ahead of the main ring',
  );
  assert.equal(Atomics.load(channel.ring.header, RING_READ), 8, 'script ring consumed');
  const clock = readScriptClock(channel.clock);
  assert.deepEqual(
    clock,
    { beat: fake.blocks / 4, bpm: 128, playing: true, frameEnd: start + QUANTUM, sampleRate: 48000 },
    'the clock carries the transport at the next quantum\'s first frame',
  );
  assert.equal(Atomics.load(channel.clock.ints, CLOCK_SEQ) % 2, 0, 'seqlock is even after a write');
  assert.equal(channel.clock.doubles[CLOCK_FRAME_END], start + QUANTUM);
  assert.ok(channel.clock.doubles[CLOCK_BEAT] > 0 && channel.clock.doubles[CLOCK_BPM] === 128);
  assert.equal(channel.clock.doubles[CLOCK_SAMPLE_RATE], 48000);

  // A header no ring can have (written by user code) is reset, never followed.
  Atomics.store(channel.ring.header, RING_WRITE, 5);
  render(proc);
  assert.equal(fake.events.length, events + 3, 'a corrupt header delivers nothing');
  assert.equal(Atomics.load(channel.ring.header, RING_WRITE), 0);
  assert.equal(Atomics.load(channel.ring.header, RING_READ), 0);
  // A huge write index is out of range for the processor's own capacity, whatever the header claims.
  Atomics.store(channel.ring.header, 2, 1 << 30);
  Atomics.store(channel.ring.header, RING_WRITE, 1 << 20);
  render(proc);
  assert.equal(fake.events.length, events + 3);

  // At most one quantum's share per script: a flood waits for later quanta.
  Atomics.store(channel.ring.header, 2, 256 * EVENT_WORDS);
  Atomics.store(channel.ring.header, RING_WRITE, 0);
  Atomics.store(channel.ring.header, RING_READ, 0);
  for (let i = 0; i < 100; i += 1) ringPushRecord(channel.ring, 60 | SCRIPT_NOTE_ON, floatBits(1), 0, 0);
  const before = fake.events.length;
  render(proc);
  assert.equal(fake.events.length - before, 32, 'per-quantum cap per script');
  render(proc);
  render(proc);
  render(proc);
  assert.equal(fake.events.length - before, 100, 'the rest follow');

  // Re-registering the same module replaces its channel; closing drops it.
  const replacement = createScriptChannel();
  proc.port.onmessage?.({
    data: { type: 'scriptChannel', moduleId: 42, ring: replacement.ring.sab, clock: replacement.clock.sab },
  });
  ringPushRecord(channel.ring, 61 | SCRIPT_NOTE_ON, 0, 0, 0);
  ringPushRecord(replacement.ring, 62 | SCRIPT_NOTE_ON, 0, 0, 0);
  const atReplace = fake.events.length;
  render(proc);
  assert.deepEqual(fake.events.slice(atReplace), [[EVENT_SCRIPT_DIRECT_NOTE, 43 | (62 << 20) | (1 << 27), 0, 0]]);
  Atomics.store(replacement.clock.ints, CLOCK_CLOSED, 1);
  ringPushRecord(replacement.ring, 63 | SCRIPT_NOTE_ON, 0, 0, 0);
  const seqAtClose = Atomics.load(replacement.clock.ints, CLOCK_SEQ);
  render(proc);
  assert.equal(fake.events.length, atReplace + 1, 'a closed channel is dropped unread');
  assert.equal(Atomics.load(replacement.clock.ints, CLOCK_SEQ), seqAtClose, 'and its clock stops');

  // Bad registrations are ignored.
  for (const bad of [
    { moduleId: -1, ring: replacement.ring.sab, clock: replacement.clock.sab },
    { moduleId: 1.5, ring: replacement.ring.sab, clock: replacement.clock.sab },
    { moduleId: 7, ring: new ArrayBuffer(64), clock: replacement.clock.sab },
    { moduleId: 7, ring: replacement.ring.sab, clock: new SharedArrayBuffer(8) },
    { moduleId: 7, ring: new SharedArrayBuffer(20), clock: replacement.clock.sab },
  ]) {
    proc.port.onmessage?.({ data: { type: 'scriptChannel', ...bad } });
  }
  ringPushRecord(replacement.ring, 63 | SCRIPT_NOTE_ON, 0, 0, 0);
  render(proc);
  assert.equal(fake.events.length, atReplace + 1, 'invalid channels never register');
}

// Recording: master and stem frames go into the take's ring, interleaved and whole; a quantum
// that does not fit is dropped and counted; Stop reports both.
{
  const width = 2 + 2 * 2;
  // Room for four quanta, one frame of which always stays empty: three fit.
  const ring = createSabRing(4 * QUANTUM * width);
  proc.port.onmessage?.({ data: { type: 'recordStart', ring: ring.sab, stems: [5, 9] } });
  assert.deepEqual(proc.port.posted.at(-1), { type: 'recordStarted', stems: 2 });
  assert.deepEqual(fake.stemTaps, [5, 9], 'the armed modules become stem taps');
  const block = fake.blocks + 1;
  render(proc);
  assert.equal(Atomics.load(ring.header, RING_WRITE), QUANTUM * width);
  assert.deepEqual(Array.from(ring.floats.subarray(0, width)), [block, -block, 100, 101, 200, 201], 'master, then each stem');
  assert.deepEqual(
    Array.from(ring.floats.subarray((QUANTUM - 1) * width, QUANTUM * width)),
    [block, -block, 100, 101, 200, 201],
    'every frame of the quantum',
  );
  render(proc);
  render(proc);
  render(proc);
  assert.equal(Atomics.load(ring.header, RING_DROPPED), QUANTUM, 'a full ring drops the whole quantum');
  assert.equal(Atomics.load(ring.header, RING_WRITE), 3 * QUANTUM * width);
  // The writer drains; recording goes on.
  Atomics.store(ring.header, RING_READ, 3 * QUANTUM * width);
  render(proc);
  assert.equal(Atomics.load(ring.header, RING_WRITE), 0, 'wraps on a frame boundary');
  proc.port.onmessage?.({ data: { type: 'recordStop' } });
  assert.deepEqual(proc.port.posted.at(-1), { type: 'recordStopped', frames: 4 * QUANTUM, dropped: QUANTUM });
  assert.deepEqual(fake.stemTaps, [], 'Stop clears the taps');
  render(proc);
  assert.equal(Atomics.load(ring.header, RING_WRITE), 0, 'nothing written after Stop');

  // createRecordRing sizes the ring in whole frames.
  const sized = createRecordRing(width, 48000);
  assert.equal(Atomics.load(sized.header, 2) % width, 0);

  // Refused starts: a ring that splits frames, no shared ring; nothing is tapped.
  proc.port.onmessage?.({ data: { type: 'recordStart', ring: createSabRing(QUANTUM * width + 1).sab, stems: [5, 9] } });
  assert.equal(proc.port.posted.at(-1)?.type, 'recordError');
  assert.deepEqual(fake.stemTaps, []);
  proc.port.onmessage?.({ data: { type: 'recordStart', ring: new ArrayBuffer(64), stems: [] } });
  assert.equal(proc.port.posted.at(-1)?.type, 'recordError');
  // A bad id never reaches the engine, and the take is refused: the host's frames count it.
  const bad = createSabRing(4 * QUANTUM * width);
  proc.port.onmessage?.({ data: { type: 'recordStart', ring: bad.sab, stems: [5, -1] } });
  assert.equal(proc.port.posted.at(-1)?.type, 'recordError');
  assert.deepEqual(fake.stemTaps, []);
  render(proc);
  assert.equal(Atomics.load(bad.header, RING_WRITE), 0);
  // No stems: master only.
  const masterOnly = createSabRing(4 * QUANTUM * 2);
  proc.port.onmessage?.({ data: { type: 'recordStart', ring: masterOnly.sab, stems: [] } });
  assert.deepEqual(proc.port.posted.at(-1), { type: 'recordStarted', stems: 0 });
  render(proc);
  assert.equal(Atomics.load(masterOnly.header, RING_WRITE), QUANTUM * 2, 'master only');
  proc.port.onmessage?.({ data: { type: 'recordStop' } });
}

// Module taps: the bus is copied to the UI every few quanta, and only while something is watched.
{
  fake = new FakeEngine();
  const tapped = makeShared();
  const taps = createTapShare(8);
  const watcher = new Engine!({
    processorOptions: {
      wasmModule: {},
      wireAbi: 77,
      events: tapped.events.sab,
      status: tapped.status.sab,
      analysis: tapped.analysis.sab,
      taps: taps.sab,
    },
  });
  await tick();
  for (let i = 0; i < 6; i += 1) render(watcher);
  assert.equal(Atomics.load(taps.seq, 0), 0, 'nothing watched, nothing copied');
  fake.tapPtr = fake._malloc(8);
  fake.HEAPU8.set([1, 2, 3, 4, 5, 6, 7, 8], fake.tapPtr);
  for (let i = 0; i < 12; i += 1) render(watcher);
  assert.equal(Atomics.load(taps.seq, 0), 2, 'one copy every six quanta');
  assert.deepEqual(Array.from(taps.bytes), [1, 2, 3, 4, 5, 6, 7, 8], 'the bus bytes arrive');
}

// Signal taps: the watch list arrives as a message; only the watched slots are copied, every few
// quanta, and nothing at all while the list is empty.
{
  fake = new FakeEngine();
  const shared = makeShared();
  const signals = createTapShare(16 + 64 * 8);
  const proc = new Engine!({
    processorOptions: {
      wasmModule: {},
      wireAbi: 77,
      events: shared.events.sab,
      status: shared.status.sab,
      analysis: shared.analysis.sab,
      signals: signals.sab,
    },
  });
  await tick();
  for (let i = 0; i < 12; i += 1) render(proc);
  assert.equal(Atomics.load(signals.seq, 0), 0, 'nothing watched, nothing copied');
  assert.equal(fake.signalPtr, 0, 'and the engine was never asked for its bus');

  proc.port.onmessage?.({ data: { type: 'signalWatches', watches: new Int32Array([3, 0, 7, 1]) } });
  assert.deepEqual(fake.signalWatches, [3, 0, 7, 1], 'the (module, port) pairs reach the engine');
  render(proc);
  assert.equal(Atomics.load(signals.seq, 0), 1, 'the first quantum after a new list publishes');
  assert.equal(Atomics.load(signals.seq, 1), 16 + 2 * 8, 'the header says how many bytes are in use');
  const firstBlock = signals.bytes[16];
  for (let i = 0; i < 6; i += 1) render(proc);
  assert.equal(Atomics.load(signals.seq, 0), 2, 'then one copy every six quanta');
  assert.equal(signals.bytes[16], (firstBlock + 6) & 0xff, 'with the newest slot bytes');

  proc.port.onmessage?.({ data: { type: 'signalWatches', watches: new Int32Array(0) } });
  assert.deepEqual(fake.signalWatches, []);
  assert.equal(Atomics.load(signals.seq, 0), 3, 'an emptied list is published once, so the UI stops drawing');
  assert.equal(Atomics.load(signals.seq, 1), 16, 'as a bus with no slots');
  for (let i = 0; i < 12; i += 1) render(proc);
  assert.equal(Atomics.load(signals.seq, 0), 3, 'and then nothing more is copied');
}

// Wrong pairing: the UI and audio modules come from different builds.
fake = new FakeEngine();
const mismatched = makeShared();
const stale = makeProcessor(mismatched, 76);
await tick();
assert.equal(Atomics.load(mismatched.status.ints, ST_READY), -1, 'ABI mismatch fails the engine');
assert.match(stale.port.posted.at(-1)?.message ?? '', /ABI mismatch/);
out = quantum()[0];
stale.process([], [out]);
assert.ok(
  out[0].every((v) => v === 0),
  'a failed engine stays silent',
);

console.log('engineProcessor.test.ts passed');
