import assert from 'node:assert/strict';
import { MIDI_PPQ, MidiCapture, encodeMidiFile, secondsToTicks } from '../../src/recording/midiFile.ts';
import { MainThreadBlockTap } from '../../src/recording/blockTap.ts';
import { formatTakeTime, newTakeId, readArmedStems, stemFileName } from '../../src/recording/takeRecorder.ts';
import { loadTakeIntoSampler } from '../../src/recording/takeSampler.ts';
import { TAKE_NAME_PATTERN, parseTakeDragPayload, takeDownloadName } from '../../src/recording/takeStore.ts';
import { createFakeModule } from './support/fakeModule.ts';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth.d.ts';

const u32 = (bytes: Uint8Array, at: number) => ((bytes[at] << 24) | (bytes[at + 1] << 16) | (bytes[at + 2] << 8) | bytes[at + 3]) >>> 0;
const text = (bytes: Uint8Array, at: number, length: number) => String.fromCharCode(...bytes.subarray(at, at + length));

/** Track chunks of an SMF: [body bytes]. */
function chunks(bytes: Uint8Array): Uint8Array[] {
  const out: Uint8Array[] = [];
  let at = 14;
  while (at < bytes.length) {
    assert.equal(text(bytes, at, 4), 'MTrk');
    const length = u32(bytes, at + 4);
    out.push(bytes.subarray(at + 8, at + 8 + length));
    at += 8 + length;
  }
  return out;
}

// ---- Standard MIDI File ------------------------------------------------------------------------

assert.equal(secondsToTicks(1, 120), 960, 'one second at 120 bpm is two quarters');
assert.equal(secondsToTicks(0.5, 60, 96), 48);
assert.equal(secondsToTicks(-1, 120), 0);

{
  const file = encodeMidiFile(
    [
      {
        name: 'Performance',
        events: [
          { time: 1, bytes: [0x90, 60, 100] },
          { time: 1, bytes: [0x80, 60, 0] }, // same tick: the off goes first
          { time: 0, bytes: [0x90, 60, 90] },
        ],
      },
      { name: 'Empty', events: [] },
    ],
    { bpm: 120, name: 'Take' },
  );
  assert.equal(text(file, 0, 4), 'MThd');
  assert.equal(u32(file, 4), 6);
  assert.deepEqual(Array.from(file.subarray(8, 14)), [0, 1, 0, 2, MIDI_PPQ >> 8, MIDI_PPQ & 0xff], 'format 1, tempo + one track');
  const [tempo, track] = chunks(file);
  // Tempo track: name, 500000 us per quarter, 4/4, end.
  const tempoAt = tempo.indexOf(0x51);
  assert.deepEqual(Array.from(tempo.subarray(tempoAt - 1, tempoAt + 5)), [0xff, 0x51, 0x03, 0x07, 0xa1, 0x20]);
  assert.deepEqual(Array.from(tempo.subarray(tempo.length - 3)), [0xff, 0x2f, 0x00]);
  // Track: name, then delta 0 note-on, delta 960 (0x87 0x40) note-off, delta 0 note-on, end.
  const name = 'Performance';
  assert.deepEqual(Array.from(track.subarray(0, 4)), [0x00, 0xff, 0x03, name.length]);
  assert.equal(text(track, 4, name.length), name);
  assert.deepEqual(Array.from(track.subarray(4 + name.length)), [
    0x00, 0x90, 60, 90,
    0x87, 0x40, 0x80, 60, 0,
    0x00, 0x90, 60, 100,
    0x00, 0xff, 0x2f, 0x00,
  ]);
}

// An MPE performance keeps its bends and channel pressure, which is a two-byte message.
{
  const capture = new MidiCapture(() => 0);
  capture.start(0);
  capture.add('performance', [0xe1, 0, 96], 0);
  capture.add('performance', [0x91, 60, 100], 0);
  capture.add('performance', [0xd1, 90], 0);
  capture.add('performance', [0x81, 60, 0], 500);
  const tracks = capture.stop(1000);
  assert.deepEqual(
    tracks[0].events.map((event) => event.bytes),
    [
      [0xe1, 0, 96],
      [0x91, 60, 100],
      [0xd1, 90, 0],
      [0x81, 60, 0],
    ],
  );
  const file = Array.from(encodeMidiFile(tracks, { bpm: 120 }));
  const body = [0x00, 0xe1, 0, 96, 0x00, 0x91, 60, 100, 0x00, 0xd1, 90, 0x83, 0x60, 0x81, 60, 0, 0x00, 0xff, 0x2f, 0x00];
  assert.deepEqual(file.slice(-body.length), body);
}

// Capture: times from the start, releases without a press dropped, held notes closed at Stop.
{
  let now = 1000;
  const capture = new MidiCapture(() => now);
  capture.noteOn('performance', 0, 60, 100);
  assert.equal(capture.noteCount(), 0, 'nothing before start');
  capture.start();
  capture.noteOff('performance', 0, 61, 1100); // pressed before the take: no off without an on
  capture.noteOn('performance', 0, 62, 127.6, 1500);
  capture.add('graph', [0x99, 36, 100], 1250);
  capture.add('graph', [0x89, 36, 0], 1300);
  capture.add('graph', [0xf8, 0, 0], 1300); // clock: not a channel voice message
  capture.add('graph', [0x90, 38], 1300); // short
  capture.add('performance', [0xb0, 64, 127], 1600);
  assert.equal(capture.noteCount(), 2);
  now = 3000;
  const tracks = capture.stop();
  assert.equal(capture.isCapturing, false);
  assert.deepEqual(
    tracks.map((track) => track.name),
    ['Performance', 'Graph'],
  );
  assert.deepEqual(tracks[0].events, [
    { time: 0.5, bytes: [0x90, 62, 127] },
    { time: 0.6, bytes: [0xb0, 64, 127] },
    { time: 2, bytes: [0x80, 62, 0] },
  ]);
  assert.deepEqual(tracks[1].events, [
    { time: 0.25, bytes: [0x99, 36, 100] },
    { time: 0.3, bytes: [0x89, 36, 0] },
  ]);
  assert.deepEqual(capture.stop(), [], 'a second stop has nothing');
  capture.add('performance', [0x90, 60, 1]);
  assert.equal(capture.noteCount(), 2, 'nothing after stop');
}

// ---- Main-thread block tap --------------------------------------------------------------------

{
  // Master block at float index 100 (interleaved), stem 0 L at 1000 and R at 2000.
  const heap = new Float32Array(4096);
  const module = {
    HEAPF32: heap,
    _bespoke_get_stem_buffer: (stem: number, channel: number) => (stem === 0 ? (channel === 0 ? 1000 : 2000) * 4 : 0),
  } as unknown as BespokeSynthModule;
  const posted: Float32Array[] = [];
  const tap = new MainThreadBlockTap({ postChunk: (samples) => posted.push(samples) }, 1, 3);
  const block = (base: number) => {
    for (let i = 0; i < 2; i += 1) {
      heap[100 + i * 2] = base + i;
      heap[100 + i * 2 + 1] = -(base + i);
      heap[1000 + i] = 10 * (base + i);
      heap[2000 + i] = -10 * (base + i);
    }
    tap.captureBlock(module, 100 * 4, 2);
  };
  block(1);
  block(3);
  assert.equal(tap.width, 4);
  assert.equal(tap.frames, 4);
  assert.equal(posted.length, 1, 'a full chunk goes out as soon as it fills');
  assert.deepEqual(Array.from(posted[0]), [1, -1, 10, -10, 2, -2, 20, -20, 3, -3, 30, -30]);
  tap.flush();
  assert.deepEqual(Array.from(posted[1]), [4, -4, 40, -40], 'Stop posts the partial chunk');
  tap.flush();
  assert.equal(posted.length, 2, 'an empty flush posts nothing');
  assert.notEqual(posted[0].buffer, posted[1].buffer, 'a posted (transferred) chunk is never reused');
}

// ---- Recorder helpers -------------------------------------------------------------------------

{
  const id = newTakeId(new Date(2026, 11, 20, 9, 5, 7), 0.5);
  assert.equal(id, 'take-20261220-090507-8000');
  assert.ok(TAKE_NAME_PATTERN.test(id));
  assert.equal(stemFileName({ id: 12, type: 'oscillator', name: 'Bass Synth #2!' }), 'stem-12-bass-synth-2.wav');
  assert.equal(stemFileName({ id: 3, type: 'x', name: '***' }), 'stem-3.wav');
  assert.ok(TAKE_NAME_PATTERN.test(stemFileName({ id: 3, type: 'x', name: 'é'.repeat(200) })));
  assert.equal(formatTakeTime(0), '0:00');
  assert.equal(formatTakeTime(75.9), '1:15');
  assert.equal(takeDownloadName({ name: 'Take 2026-12-20 09:05:07' }, 'Bass/Lead', 'wav'), 'Take 2026-12-20 09-05-07 - Bass-Lead.wav');
  assert.deepEqual(parseTakeDragPayload(JSON.stringify({ takeId: 'take-1', file: 'master.wav', label: 'M' })), {
    takeId: 'take-1',
    file: 'master.wav',
    label: 'M',
  });
  assert.equal(parseTakeDragPayload(JSON.stringify({ takeId: '../x', file: 'master.wav' })), null);
  assert.equal(parseTakeDragPayload('not json'), null);
}

{
  const fake = createFakeModule();
  const json = JSON.stringify([
    { id: 4, type: 'oscillator', name: 'Osc' },
    { id: 4, type: 'oscillator', name: 'dupe' },
    { id: -1, type: 'bad' },
    { id: 9, type: 'compressor' },
  ]);
  (fake.module as unknown as Record<string, unknown>)._bespoke_get_stem_armed_json = () => fake.module.stringToNewUTF8(json);
  assert.deepEqual(readArmedStems(fake.module), [
    { id: 4, type: 'oscillator', name: 'Osc' },
    { id: 9, type: 'compressor', name: 'compressor' },
  ]);
}

// ---- Take into a Sampler ----------------------------------------------------------------------

{
  const fake = createFakeModule({ samplerId: 7 });
  const created: unknown[][] = [];
  const extra = fake.module as unknown as Record<string, unknown>;
  extra._bespoke_get_modules_json = () => fake.module.stringToNewUTF8('[]');
  extra.ccall = (_name: string, _ret: string, _types: string[], args: unknown[]) => {
    created.push(args);
    return 31;
  };
  const stored: Array<{ hash: string; name: string }> = [];
  const deps = {
    read: async (takeId: string, file: string) => (takeId === 'take-1' && file === 'master.wav' ? new Blob([new Uint8Array(64)]) : null),
    put: async (hash: string, _buffer: ArrayBuffer, name: string) => {
      stored.push({ hash, name });
    },
  };

  // Dropped on a sampler: that sampler gets it.
  const onSampler = await loadTakeIntoSampler(fake.module, 'take-1', 'master.wav', 'T - Master.wav', { moduleId: 5, type: 'sampler', worldX: 0, worldY: 0 }, deps);
  assert.equal(onSampler.ok, true);
  assert.equal(onSampler.samplerId, 5);
  assert.equal(onSampler.created, false);
  assert.deepEqual(fake.assigned.at(-1), { moduleId: 5, hash: onSampler.hash });
  assert.deepEqual(stored.at(-1), { hash: onSampler.hash, name: 'T - Master.wav' }, 'persisted by content hash');

  // Dropped elsewhere: a new sampler at the drop point.
  const elsewhere = await loadTakeIntoSampler(fake.module, 'take-1', 'master.wav', 'T - Master.wav', { moduleId: 2, type: 'oscillator', worldX: 120, worldY: 80 }, deps);
  assert.equal(elsewhere.created, true);
  assert.equal(elsewhere.samplerId, 31);
  assert.deepEqual(created.at(-1), ['sampler', 120, 80]);

  // No target: the patch's first sampler.
  const first = await loadTakeIntoSampler(fake.module, 'take-1', 'master.wav', 'T - Master.wav', null, deps);
  assert.equal(first.samplerId, 7);

  // Failures say why.
  assert.match((await loadTakeIntoSampler(fake.module, 'take-1', 'take.mid', 'x', null, deps)).message, /WAV/);
  assert.match((await loadTakeIntoSampler(fake.module, 'take-1', 'gone.wav', 'x', null, deps)).message, /gone/);
  const undecodable = createFakeModule({ loadSample: () => -1 });
  assert.equal((await loadTakeIntoSampler(undecodable.module, 'take-1', 'master.wav', 'x', null, deps)).ok, false);
  const failingPut = { ...deps, put: async () => Promise.reject(new Error('quota')) };
  const unsaved = await loadTakeIntoSampler(fake.module, 'take-1', 'master.wav', 'T', { moduleId: 5, type: 'sampler', worldX: 0, worldY: 0 }, failingPut);
  assert.equal(unsaved.ok, true, 'plays this session even if the store is full');
  assert.equal(unsaved.persisted, false);
}

console.log('recording.test.ts passed');
