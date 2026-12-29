import assert from 'node:assert/strict';
import {
  MAX_CLIP_BEATS,
  MAX_CLIP_NOTES,
  MAX_IMPORTED_CLIPS,
  MAX_IMPORTED_NOTES,
  MAX_MIDI_BYTES,
  clipsToPatchJson,
  readMidiFile,
  type MidiFileContents,
} from '../../src/clips/midiReader.ts';
import { importMidiFile, isMidiFile, type TempoAnswer, type TempoQuestion } from '../../src/clips/midiImport.ts';
import { encodeMidiFile, type MidiTrack } from '../../src/recording/midiFile.ts';
import { MpeOutput, type MidiOutNote } from '../../src/mpe/mpeOutput.ts';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth.d.ts';

// ---- building files by hand --------------------------------------------------------------------

const ascii = (text: string): number[] => Array.from(text, (c) => c.charCodeAt(0));
const be32 = (n: number): number[] => [(n >>> 24) & 0xff, (n >>> 16) & 0xff, (n >>> 8) & 0xff, n & 0xff];
const chunk = (type: string, body: number[]): number[] => [...ascii(type), ...be32(body.length), ...body];
const header = (format: number, tracks: number, division = 96): number[] =>
  chunk('MThd', [0, format, tracks >> 8, tracks & 0xff, (division >> 8) & 0xff, division & 0xff]);
const END = [0x00, 0xff, 0x2f, 0x00];
const file = (format: number, tracks: number[][], division = 96): Uint8Array =>
  Uint8Array.from([...header(format, tracks.length, division), ...tracks.flatMap((track) => chunk('MTrk', track))]);
const trackName = (text: string): number[] => [0x00, 0xff, 0x03, text.length, ...ascii(text)];

function read(bytes: Uint8Array, name = 'song'): MidiFileContents {
  const result = readMidiFile(bytes, name);
  assert.ok(result.ok, result.ok ? '' : result.error);
  return result.file;
}
function refusal(bytes: Uint8Array): string {
  const result = readMidiFile(bytes);
  assert.ok(!result.ok, 'the file should be refused');
  return result.error;
}
const plain = (contents: MidiFileContents) =>
  contents.clips.map((clip) => clip.notes.map((n) => [n.start, n.length, n.pitch, Math.round(n.velocity * 127)]));

// ---- export, then import -----------------------------------------------------------------------

{
  // What a take writes, from notes on a 480th grid: triplets, a chord, a repeated key, a held note.
  const clip = [
    { start: 0, length: 0.5, pitch: 60, velocity: 100 },
    { start: 0, length: 0.5, pitch: 64, velocity: 1 },
    { start: 1 / 3, length: 1 / 3, pitch: 72, velocity: 127 },
    { start: 0.5, length: 1.25, pitch: 60, velocity: 80 },
    { start: 7, length: 8.5, pitch: 0, velocity: 64 },
    { start: 14.75, length: 0.25, pitch: 127, velocity: 64 },
  ];
  for (const bpm of [120, 93.7, 311]) {
    const events: MidiTrack['events'] = clip.flatMap((n) => [
      { time: (n.start * 60) / bpm, bytes: [0x90, n.pitch, n.velocity] as [number, number, number] },
      { time: ((n.start + n.length) * 60) / bpm, bytes: [0x80, n.pitch, 0] as [number, number, number] },
    ]);
    const contents = read(encodeMidiFile([{ name: 'Lead', events }], { bpm, name: 'Take 1' }));
    assert.equal(contents.clips.length, 1);
    assert.equal(contents.clips[0].name, 'Lead');
    assert.equal(contents.clips[0].length, 16, 'whole bars');
    assert.ok(Math.abs((contents.bpm ?? 0) - bpm) < 0.001);
    assert.deepEqual(
      contents.clips[0].notes.map((n) => ({ ...n, velocity: Math.round(n.velocity * 127) })),
      clip,
      'the notes come back exactly, a triplet included',
    );
  }
}

// ---- the format --------------------------------------------------------------------------------

{
  // Running status, note-on with velocity 0 as the note-off, and running status over a meta event.
  const contents = read(file(0, [[
    ...trackName('Piano'),
    0x00, 0xff, 0x51, 0x03, 0x09, 0x27, 0xc0, // 100 bpm
    0x00, 0xff, 0x58, 0x04, 0x03, 0x02, 0x18, 0x08, // 3/4
    0x00, 0x90, 60, 100, 0x60, 60, 0, 0x00, 62, 90,
    0x30, 0xff, 0x01, 0x02, ...ascii('hi'),
    0x30, 62, 0,
    ...END,
  ]]));
  assert.deepEqual(plain(contents), [[[0, 1, 60, 100], [1, 1, 62, 90]]]);
  assert.equal(contents.clips[0].name, 'Piano');
  assert.equal(contents.bpm, 100);
  assert.deepEqual(contents.timeSignature, { beats: 3, unit: 4 });
  assert.equal(contents.clips[0].length, 3, 'one bar of 3/4');
  assert.equal(contents.damaged, false);
}
{
  // Type 0 is split by channel, in channel order; type 1 gives one clip per track with notes.
  const type0 = read(file(0, [[...trackName('Band'), 0, 0x99, 36, 100, 0, 0x90, 60, 100, 0x60, 0x89, 36, 0, 0, 0x80, 60, 0, ...END]]));
  assert.deepEqual(type0.clips.map((c) => c.name), ['Band ch 1', 'Band ch 10']);
  const type1 = read(file(1, [
    [...trackName('Conductor'), ...END],
    [...trackName('Bass'), 0, 0x91, 36, 100, 0x60, 0x81, 36, 0, ...END],
    [0, 0x91, 48, 100, 0x81, 0x40, 0x81, 48, 0, ...END],
  ]));
  assert.deepEqual(type1.clips.map((c) => c.name), ['Bass', 'Track 3']);
  assert.deepEqual(type1.clips.map((c) => c.length), [4, 4], 'one length, so the clips loop together');
  assert.equal(read(file(0, [[0, 0x90, 60, 1, 1, 60, 0, ...END]]), 'my song').clips[0].name, 'my song');
  assert.equal(type1.bpm, null, 'no tempo in the file');
}
{
  // The same key twice before a release: the first note-off ends the first note.
  const contents = read(file(0, [[0, 0x90, 60, 10, 0x30, 60, 20, 0x30, 60, 0, 0x30, 60, 0, ...END]]));
  assert.deepEqual(plain(contents), [[[0, 1, 60, 10], [0.5, 1, 60, 20]]]);
  // A key that is never released ends with its track, and a stray release is ignored.
  assert.deepEqual(plain(read(file(0, [[0, 0x80, 50, 0, 0, 0x90, 60, 10, 0x60, 0x80, 61, 0, ...END]]))), [[[0, 1, 60, 10]]]);
}
{
  // The tempo that counts is the one at the first note, wherever its track is.
  const contents = read(file(1, [
    [0, 0xff, 0x51, 3, 0x07, 0xa1, 0x20, 0x60, 0xff, 0x51, 3, 0x0f, 0x42, 0x40, 0x81, 0x40, 0xff, 0x51, 3, 0x07, 0xa1, 0x20, ...END],
    [0x81, 0x00, 0x90, 60, 10, 0x60, 60, 0, ...END],
  ]));
  assert.equal(contents.bpm, 60);
  assert.equal(contents.changesTempo, true);
}
{
  // Frames per second: 25 fps x 40 ticks is a millisecond, and 500 of them a beat at 120 bpm.
  const contents = read(file(0, [[0x83, 0x74, 0x90, 60, 10, 0x87, 0x68, 60, 0, ...END]], ((256 - 25) << 8) | 40));
  assert.deepEqual(plain(contents), [[[1, 2, 60, 10]]]);
}
{
  // Sysex, unknown chunks, a long header, program changes and names in either encoding.
  const track = [0, 0xf0, 0x03, 0x7e, 0x09, 0xf7, 0, 0xc0, 5, 0, 0xff, 0x03, 0x02, 0xc3, 0xa9, 0, 0x90, 60, 10, 0x60, 60, 0, ...END];
  const latin = [0, 0xff, 0x03, 0x03, 0x41, 0xe9, 0x0a, 0, 0x90, 60, 10, 0x60, 60, 0, ...END];
  const bytes = Uint8Array.from([
    ...ascii('MThd'), ...be32(8), 0, 1, 0, 2, 0, 96, 1, 2,
    ...chunk('XFIH', [1, 2, 3]), ...chunk('MTrk', track), ...chunk('MTrk', latin),
  ]);
  assert.deepEqual(read(bytes).clips.map((c) => c.name), ['é', 'Aé']);
}

// ---- MPE ---------------------------------------------------------------------------------------

{
  // What the app's own MPE output sends stays one clip, each note with its own expression.
  const events: MidiTrack['events'] = [];
  const mpe = new MpeOutput();
  const push = (time: number, bytes: number[]) => events.push({ time, bytes: [bytes[0], bytes[1], bytes[2] ?? 0] });
  const send = (time: number, note: Partial<MidiOutNote> & Pick<MidiOutNote, 'kind' | 'pitch' | 'noteId'>) => {
    const full = { velocity: 100, channel: 0, expression: { bend: 0, pressure: 0, slide: 0.5 }, ...note };
    for (const bytes of mpe.encode(full)) push(time, bytes);
  };
  send(0, { kind: 'on', pitch: 60, noteId: 1, expression: { bend: 0.5, pressure: 0, slide: 0.25 } });
  send(0, { kind: 'on', pitch: 67, noteId: 2 });
  send(0.25, { kind: 'expression', pitch: 60, noteId: 1, expression: { bend: 3, pressure: 0.8, slide: 1 } });
  send(0.3, { kind: 'expression', pitch: 60, noteId: 1, expression: { bend: 0, pressure: 0.1, slide: 1 } });
  send(0.5, { kind: 'off', pitch: 60, noteId: 1 });
  send(0.5, { kind: 'off', pitch: 67, noteId: 2 });
  const contents = read(encodeMidiFile([{ name: 'Graph', events }], { bpm: 120 }));
  assert.deepEqual(plain(contents), [[[0, 1, 60, 100], [0, 1, 67, 100]]]);
  const [bent, straight] = contents.clips[0].notes.map((n) => n.expression!);
  assert.ok(Math.abs(bent.bend - 0.5) < 0.01, 'the bend it was struck with');
  assert.ok(Math.abs(bent.pressure - 0.8) < 0.01, 'the pressure at its peak');
  assert.ok(Math.abs(bent.slide - 0.25) < 0.01);
  assert.deepEqual([straight.bend, straight.pressure], [0, 0]);

  // A pitch wheel on an ordinary channel is not the note's own.
  const wheel = read(file(0, [[0, 0xe0, 0, 0x7f, 0, 0x90, 60, 10, 0x60, 60, 0, ...END]]));
  assert.equal(wheel.clips[0].notes[0].expression, undefined);
}

// ---- limits ------------------------------------------------------------------------------------

{
  const notes: number[] = [0, 0x90, 60, 1];
  for (let i = 0; i < MAX_CLIP_NOTES + 9; i += 1) notes.push(1, 60, 0, 1, 60, 1);
  const contents = read(file(0, [[...notes, ...END]]));
  assert.equal(contents.clips[0].notes.length, MAX_CLIP_NOTES);
  assert.equal(contents.droppedNotes, 10);

  // Five full tracks go over the limit of the whole file.
  const many = read(file(1, Array.from({ length: 5 }, () => [...notes, ...END])));
  const kept = many.clips.reduce((sum, clip) => sum + clip.notes.length, 0);
  assert.ok(kept <= MAX_IMPORTED_NOTES);
  assert.equal(kept + many.droppedNotes, 5 * (MAX_CLIP_NOTES + 10));

  const tracks = read(file(1, Array.from({ length: 40 }, () => [0, 0x90, 60, 9, 9, 60, 0, ...END])));
  assert.equal(tracks.clips.length, MAX_IMPORTED_CLIPS);
  assert.equal(tracks.droppedClips, 8);
  assert.equal(tracks.droppedNotes, 8);

  // The end of the beat axis: 4 bytes of delta at one tick a beat go far past it.
  const late = read(file(0, [[0, 0x90, 60, 9, 0xff, 0xff, 0xff, 0x7f, 60, 0, 0, 61, 9, 1, 61, 0, ...END]], 1));
  assert.equal(late.clips[0].notes.length, 1);
  assert.equal(late.clips[0].notes[0].length, MAX_CLIP_BEATS);
  assert.equal(late.droppedNotes, 1);
}

// ---- files that are not what they say ----------------------------------------------------------

const good = file(1, [
  [...trackName('A'), 0, 0xff, 0x51, 3, 0x07, 0xa1, 0x20, 0, 0xff, 0x58, 4, 6, 3, 24, 8, ...END],
  [...trackName('B'), 0, 0x90, 60, 100, 0x60, 60, 0, 0, 0xe1, 0, 0x50, 0, 0x91, 64, 90, 0, 0xd1, 80, 0x60, 0x81, 64, 0, ...END],
  [0, 0xb0, 101, 0, 0, 100, 6, 0, 6, 15, 0, 0x92, 70, 90, 0x60, 0x82, 70, 64, ...END],
]);
{
  assert.match(refusal(new Uint8Array(0)), /not a MIDI file/);
  assert.match(refusal(Uint8Array.from(ascii('RIFF....RMIDdata....'))), /not a MIDI file/);
  assert.match(refusal(good.subarray(0, 13)), /not a MIDI file/);
  assert.match(refusal(file(2, [[0, 0x90, 60, 9, 9, 60, 0, ...END]])), /type 2/);
  assert.match(refusal(file(1, [])), /no notes/);
  assert.match(refusal(file(1, [[...trackName('Only a name'), ...END]])), /no notes/);
  assert.match(refusal(file(0, [[0, 0x90, 60, 9, 9, 60, 0, ...END]], 0)), /header/);
  assert.match(refusal(file(0, [[0, 0x90, 60, 9, 9, 60, 0, ...END]], 0xe700)), /header/, 'no ticks in a frame');
  assert.match(refusal(file(0, [[60, 100, 60, 0]])), /damaged/, 'a data byte with no status before it');
  assert.match(refusal(new Uint8Array(MAX_MIDI_BYTES + 1)), /too large/);
  assert.match(refusal(file(0, [[0xff, 0xff, 0xff, 0x7f, 0x90, 60, 9, 9, 60, 0, ...END]], 1)), /start after 16,384 beats/);
  const longHeader = Uint8Array.from(good);
  longHeader.set([0xff, 0xff, 0xff, 0xff], 4);
  assert.match(refusal(longHeader), /header/);

  // Cut off or corrupted half way: what came before is kept, and it says so.
  const cut = read(good.subarray(0, good.length - 6));
  assert.equal(cut.damaged, true);
  assert.equal(cut.clips.length, 3, 'a key left down by the cut ends with its track');
  const hugeTrack = Uint8Array.from([...header(0, 1), ...ascii('MTrk'), 0xff, 0xff, 0xff, 0xff, 0, 0x90, 60, 9, 9, 60, 0]);
  assert.equal(read(hugeTrack).damaged, true);
  const padded = Uint8Array.from([...good, 0, 0, 0]);
  assert.equal(read(padded).damaged, false, 'padding at the end');
  assert.equal(read(good.subarray(0, good.lastIndexOf(0x4d))).damaged, true, 'a track is missing');
  assert.equal(read(file(0, [[0, 0x90, 60, 9, 9, 60, 0, 0, 0xff, 1, 0xff, 0xff, 0xff, 0xff, 0]])).damaged, true, 'an endless length');
  assert.equal(read(file(0, [[0, 0x90, 60, 9, 9, 60, 0, 0, 0x90, 0x90, 0x90]])).damaged, true, 'a status byte as data');
}

/** Whatever the bytes were, what comes out is a clip the app can use. */
function checkContents(contents: MidiFileContents): void {
  assert.ok(contents.clips.length >= 1 && contents.clips.length <= MAX_IMPORTED_CLIPS);
  assert.ok(contents.bpm === null || (contents.bpm > 0 && Number.isFinite(contents.bpm)));
  for (const clip of contents.clips) {
    assert.ok(clip.notes.length >= 1 && clip.notes.length <= MAX_CLIP_NOTES);
    assert.ok(clip.length > 0 && clip.length <= MAX_CLIP_BEATS);
    let last = 0;
    for (const note of clip.notes) {
      assert.ok(note.start >= last && note.length > 0 && note.start + note.length <= MAX_CLIP_BEATS + 1e-9);
      assert.ok(Number.isInteger(note.pitch) && note.pitch >= 0 && note.pitch <= 127);
      assert.ok(note.velocity > 0 && note.velocity <= 1);
      if (note.expression) {
        const { bend, pressure, slide } = note.expression;
        assert.ok(Math.abs(bend) <= 96 && pressure >= 0 && pressure <= 1 && slide >= 0 && slide <= 1);
      }
      last = note.start;
    }
  }
}

{
  // Every prefix, every byte set to the values that hurt, and seeded random damage.
  let random = 0x2f6e2b1;
  const next = (limit: number): number => {
    random = (Math.imul(random, 1103515245) + 12345) & 0x7fffffff;
    return (random >>> 8) % limit;
  };
  const tryRead = (bytes: Uint8Array): void => {
    const result = readMidiFile(bytes, 'fuzz');
    if (result.ok) checkContents(result.file);
    else assert.ok(result.error.length > 0);
  };
  for (let length = 0; length <= good.length; length += 1) tryRead(good.subarray(0, length));
  for (let at = 0; at < good.length; at += 1) {
    for (const value of [0x00, 0x01, 0x7f, 0x80, 0x90, 0xf0, 0xf7, 0xff]) {
      const bytes = Uint8Array.from(good);
      bytes[at] = value;
      tryRead(bytes);
    }
  }
  for (let round = 0; round < 20000; round += 1) {
    let bytes = Array.from(good);
    for (let edits = 1 + next(6); edits > 0; edits -= 1) {
      const at = next(bytes.length);
      const kind = next(4);
      if (kind === 0) bytes[at] = next(256);
      else if (kind === 1) bytes.splice(at, 1 + next(5));
      else if (kind === 2) bytes.splice(at, 0, ...Array.from({ length: 1 + next(6) }, () => next(256)));
      else bytes = [...bytes.slice(0, at), ...bytes.slice(next(bytes.length))];
      if (bytes.length === 0) bytes = [0];
    }
    tryRead(Uint8Array.from(bytes));
  }
}
{
  // The largest files allowed that are the most work are still read in a moment: keys never
  // released under a stream of pressure, one-byte events, and tracks of nothing.
  const worst: number[][] = [[0, 0x92, 60, 1, 0, 61, 1, 0, 0xd2, 1], [0, 0x90, 60, 1]];
  const fillers = [[0, 0x01], [0, 60, 1]];
  for (const [i, start] of worst.entries()) {
    const bytes = new Uint8Array(MAX_MIDI_BYTES);
    const body = MAX_MIDI_BYTES - 22;
    bytes.set([...header(0, 1), ...ascii('MTrk'), ...be32(body), ...start]);
    for (let at = 22 + start.length; at + fillers[i].length <= bytes.length; at += fillers[i].length) bytes.set(fillers[i], at);
    const before = performance.now();
    checkContents(read(bytes));
    assert.ok(performance.now() - before < 5000, 'no input makes the page hang');
  }
  const empty = new Uint8Array(MAX_MIDI_BYTES);
  empty.set(header(1, 1));
  for (let at = 14; at + 8 <= empty.length; at += 8) empty.set(ascii('MTrk'), at);
  assert.match(refusal(empty), /no notes/);
}

// ---- the import --------------------------------------------------------------------------------

assert.ok(isMidiFile('A.MID') && isMidiFile('b.midi') && !isMidiFile('mid.wav') && !isMidiFile('x.midi.json'));

function importInto(options: { tempo?: number; answer?: TempoAnswer } = {}) {
  const calls: Array<{ json: string; x: number; y: number; bpm: number }> = [];
  const questions: TempoQuestion[] = [];
  const messages: string[] = [];
  let text = '';
  const module = {
    stringToNewUTF8: (value: string) => {
      text = value;
      return 1;
    },
    _free: () => undefined,
    _bespoke_get_tempo: () => options.tempo ?? 120,
    _bespoke_import_note_clips: (_ptr: number, x: number, y: number, bpm: number) => {
      calls.push({ json: text, x, y, bpm });
      return (JSON.parse(text) as { modules: unknown[] }).modules.length;
    },
  } as unknown as BespokeSynthModule;
  const run = (bytes: Uint8Array, name = 'song.mid', at?: { x: number; y: number }) =>
    importMidiFile(
      { name, size: bytes.length, arrayBuffer: () => Promise.resolve(Uint8Array.from(bytes).buffer) },
      {
        getModule: () => module,
        notify: (message) => messages.push(message),
        askTempo: (question) => {
          questions.push(question);
          return Promise.resolve(options.answer ?? 'keep');
        },
      },
      at,
    );
  return { run, calls, questions, messages };
}

{
  // The patch plays at the file's tempo already: no question.
  const same = importInto({ tempo: 120 });
  assert.equal(await same.run(good, 'song.mid', { x: 10, y: 50 }), 3);
  assert.equal(same.questions.length, 0);
  assert.deepEqual([same.calls[0].x, same.calls[0].y, same.calls[0].bpm], [10, 50, 0]);
  assert.match(same.messages[0], /Imported 3 clips from song\.mid/);
  const module = (JSON.parse(same.calls[0].json) as { modules: Array<{ type: string; title: string; extras: { clip: string } }> }).modules[0];
  assert.equal(module.type, 'noteclip');
  assert.equal(module.title, 'B ch 1');
  assert.deepEqual(JSON.parse(module.extras.clip), { length: 3, notes: [[0, 1, 60, 100 / 127]] });
}
{
  const changed = importInto({ tempo: 90, answer: 'file' });
  assert.equal(await changed.run(good), 3);
  assert.deepEqual([changed.questions[0].bpm, changed.questions[0].current, changed.questions[0].clips], [120, 90, 3]);
  assert.equal(changed.calls[0].bpm, 120);
  const kept = importInto({ tempo: 90, answer: 'keep' });
  await kept.run(good);
  assert.equal(kept.calls[0].bpm, 0);
  const cancelled = importInto({ tempo: 90, answer: 'cancel' });
  assert.equal(await cancelled.run(good), 0);
  assert.equal(cancelled.calls.length, 0);
}
{
  const refused = importInto();
  assert.equal(await refused.run(Uint8Array.from(ascii('not a midi file at all')), 'x.mid'), 0);
  assert.match(refused.messages[0], /Could not import x\.mid: it is not a MIDI file/);
  const notes: number[] = [0, 0x90, 60, 1];
  for (let i = 0; i < MAX_CLIP_NOTES; i += 1) notes.push(1, 60, 0, 1, 60, 1);
  const limited = importInto();
  await limited.run(file(0, [[...notes, ...END]]));
  assert.match(limited.messages[0], /1 note left out: a clip holds 16,384/);
}
assert.equal((JSON.parse(clipsToPatchJson([])) as { modules: unknown[] }).modules.length, 0);
