import { test } from 'node:test';
import assert from 'node:assert/strict';
import { finishExport } from '../../src/export/finish.ts';
import {
  exportProblem,
  lengthSeconds,
  MAX_TAIL_SECONDS,
  normalizeGain,
  SILENCE_SECONDS,
  stemEntryName,
  type ExportOptions,
} from '../../src/export/plan.ts';
import { renderChannels, type BlockEngine } from '../../src/export/renderJob.ts';
import { resample } from '../../src/export/resample.ts';
import { encodeWav } from '../../src/export/wav.ts';
import { buildZip, crc32 } from '../../src/export/zip.ts';

const RATE = 8000;

const options = (over: Partial<ExportOptions> = {}): ExportOptions => ({
  length: { unit: 'seconds', value: 1 },
  tail: false,
  bits: 16,
  sampleRate: RATE,
  normalize: false,
  stems: [],
  ...over,
});

/** A stereo engine whose sample at frame n is `signal(n, tailStart)`. */
function engine(signal: (frame: number, tailAt: number) => number): BlockEngine & { tailAt: number } {
  let at = 0;
  const self = {
    tailAt: Number.POSITIVE_INFINITY,
    render: (frames: number) => {
      const block = new Float32Array(frames);
      for (let i = 0; i < frames; i += 1) block[i] = signal(at + i, self.tailAt);
      at += frames;
      return [block, block];
    },
    setTailMode: (enabled: boolean) => {
      if (enabled) self.tailAt = at;
    },
  };
  return self;
}

const text = (bytes: Uint8Array, offset: number, length: number) =>
  String.fromCharCode(...bytes.subarray(offset, offset + length));

void test('bars become seconds at the patch tempo', () => {
  assert.equal(lengthSeconds({ unit: 'bars', value: 16 }, 120), 32);
  assert.equal(lengthSeconds({ unit: 'seconds', value: 2.5 }, 90), 2.5);
});

void test('an export that is too long or empty is refused with a reason', () => {
  assert.equal(exportProblem(options(), 120, 48000), null);
  assert.match(exportProblem(options({ length: { unit: 'seconds', value: 0 } }), 120, 48000) ?? '', /above zero/);
  assert.match(exportProblem(options({ length: { unit: 'bars', value: 1000 } }), 120, 48000) ?? '', /minutes/);
  const stems = Array.from({ length: 8 }, (_, id) => ({ id, name: 'x' }));
  const long = options({ length: { unit: 'seconds', value: 600 }, stems });
  assert.match(exportProblem(long, 120, 48000) ?? '', /too long/);
});

void test('WAV headers and samples match the chosen depth', () => {
  const plane = Float32Array.from([0, 1, -1, 2]);
  for (const bits of [16, 24, 32] as const) {
    const wav = encodeWav([plane, plane], 44100, bits);
    const view = new DataView(wav.buffer);
    assert.equal(text(wav, 0, 4), 'RIFF');
    assert.equal(view.getUint32(4, true), wav.length - 8);
    assert.equal(view.getUint16(20, true), bits === 32 ? 3 : 1);
    assert.equal(view.getUint16(22, true), 2);
    assert.equal(view.getUint32(24, true), 44100);
    assert.equal(view.getUint16(34, true), bits);
    assert.equal(view.getUint32(40, true), 4 * 2 * (bits / 8));
    const last = wav.length - bits / 8;
    // Integer formats clip; float keeps the overshoot.
    if (bits === 16) assert.equal(view.getInt16(last, true), 32767);
    else if (bits === 24) assert.deepEqual([...wav.subarray(last)], [0xff, 0xff, 0x7f]);
    else assert.equal(view.getFloat32(last, true), 2);
  }
});

void test('resampling keeps a tone at its pitch and level', () => {
  const sine = Float32Array.from({ length: 48000 }, (_, i) => Math.sin((2 * Math.PI * 1000 * i) / 48000));
  for (const rate of [44100, 96000]) {
    const out = resample(sine, 48000, rate);
    assert.equal(out.length, rate);
    let worst = 0;
    for (let i = 200; i < out.length - 200; i += 1) {
      worst = Math.max(worst, Math.abs(out[i] - Math.sin((2 * Math.PI * 1000 * i) / rate)));
    }
    assert.ok(worst < 1e-3, `error ${worst} at ${rate}`);
  }
  assert.equal(resample(sine, 48000, 48000), sine);
});

void test('the render stops at the length without a tail', () => {
  const rendered = renderChannels(engine(() => 0.5), { frames: 1000, tail: false, sampleRate: RATE }, () => {});
  assert.equal(rendered.frames, 1000);
  assert.equal(rendered.channels[1].length, 1000);
});

void test('the tail ends where the sound does', () => {
  const source = engine((frame, tailAt) => (frame < tailAt + 500 ? 0.5 : 0));
  const rendered = renderChannels(source, { frames: RATE, tail: true, sampleRate: RATE }, () => {});
  assert.equal(source.tailAt, RATE);
  assert.equal(rendered.frames, RATE + 500);
  assert.equal(rendered.stillSounding, false);
});

void test('an echo after a gap shorter than the silence window stays in the tail', () => {
  const echo = RATE + (SILENCE_SECONDS - 1) * RATE;
  const rendered = renderChannels(
    engine((frame) => (frame < 10 || frame === echo ? 0.5 : 0)),
    { frames: RATE, tail: true, sampleRate: RATE },
    () => {},
  );
  assert.equal(rendered.frames, echo + 1);
});

void test('a tail never shortens the export, and a drone is faded out at the limit', () => {
  const quiet = renderChannels(engine(() => 0), { frames: RATE, tail: true, sampleRate: RATE }, () => {});
  assert.equal(quiet.frames, RATE);
  const drone = renderChannels(engine(() => 0.5), { frames: RATE, tail: true, sampleRate: RATE }, () => {});
  assert.equal(drone.frames, RATE + MAX_TAIL_SECONDS * RATE);
  assert.equal(drone.stillSounding, true);
  assert.equal(drone.channels[0][drone.frames - 1], 0);
  assert.equal(drone.channels[0][RATE], 0.5);
});

void test('progress rises to 1 over the length', () => {
  const seen: number[] = [];
  renderChannels(engine(() => 0), { frames: 4 * RATE, tail: false, sampleRate: RATE }, (fraction) => seen.push(fraction));
  assert.ok(seen.length >= 8);
  assert.deepEqual(seen, [...seen].sort((a, b) => a - b));
  assert.ok(seen[seen.length - 1] > 0.9 && seen[seen.length - 1] <= 1);
});

void test('normalizing uses one gain for the master and its stems', () => {
  const channels = [0.25, 0.25, 0.5, 0.5].map((level) => new Float32Array(16).fill(level));
  const file = finishExport(
    { channels, frames: 16, stillSounding: false },
    options({ normalize: true, bits: 32, stems: [{ id: 3, name: 'Kick / 1' }] }),
    RATE,
    'My patch',
    () => {},
  );
  assert.equal(file.fileName, 'My patch-stems.zip');
  assert.ok(Math.abs(channels[2][0] - normalizeGain(1)) < 1e-6);
  assert.ok(Math.abs(channels[0][0] - channels[2][0] / 2) < 1e-6);
});

void test('stems are a zip with the master first', () => {
  const channels = Array.from({ length: 4 }, () => new Float32Array(8));
  const file = finishExport(
    { channels, frames: 8, stillSounding: false },
    options({ stems: [{ id: 3, name: 'Kick / 1' }] }),
    RATE,
    '',
    () => {},
  );
  assert.equal(file.fileName, 'bespokesynth-export-stems.zip');
  const view = new DataView(file.bytes.buffer);
  const end = file.bytes.length - 22;
  assert.equal(view.getUint32(end, true), 0x06054b50);
  assert.equal(view.getUint16(end + 10, true), 2);
  assert.equal(text(file.bytes, 30, 10), 'master.wav');
  assert.equal(stemEntryName(0, 'Kick / 1'), '01-Kick - 1.wav');
});

void test('zip entries carry their CRC', () => {
  assert.equal(crc32(new TextEncoder().encode('123456789')), 0xcbf43926);
  const zip = buildZip([{ name: 'a', data: new TextEncoder().encode('123456789') }]);
  assert.equal(new DataView(zip.buffer).getUint32(14, true), 0xcbf43926);
});
