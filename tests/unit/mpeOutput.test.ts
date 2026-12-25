import assert from 'node:assert/strict';
import test from 'node:test';

import { MidiOutputRouter } from '../../src/midi.ts';
import { MpeInput } from '../../src/mpe/mpeInput.ts';
import { MpeOutput, type MidiOutNote } from '../../src/mpe/mpeOutput.ts';
import { NO_EXPRESSION, type NoteExpression } from '../../src/mpe/noteExpression.ts';

const note = (
  kind: MidiOutNote['kind'],
  pitch: number,
  noteId: number,
  expression: Partial<NoteExpression> = {},
  channel = 0,
): MidiOutNote => ({ kind, pitch, velocity: 100, channel, noteId, expression: { ...NO_EXPRESSION, ...expression } });

const channelOf = (messages: number[][]) => messages[messages.length - 1][0] & 0x0f;

void test('every note gets a member channel, set up before it starts', () => {
  const out = new MpeOutput();
  const first = out.encode(note('on', 60, 1, { bend: 24, pressure: 0.5, slide: 1 }));
  assert.deepEqual(first, [
    [0xe1, 0x00, 0x60], // 24 of 48 semitones
    [0xd1, 64],
    [0xb1, 74, 127],
    [0x91, 60, 100],
  ]);
  const second = out.encode(note('on', 60, 2));
  assert.equal(channelOf(second), 2, 'the same pitch from another finger is another channel');
  assert.deepEqual(out.encode(note('expression', 0, 2, { pressure: 1 })), [[0xd2, 127]], 'only what changed');
  assert.deepEqual(out.encode(note('expression', 0, 2, { pressure: 1 })), []);
  assert.deepEqual(out.encode(note('expression', 0, 99, { pressure: 1 })), [], 'a gesture that plays nothing');
  assert.deepEqual(out.encode(note('off', 60, 1)), [[0x81, 60, 0]]);
  assert.deepEqual(out.encode(note('off', 60, 1)), [], 'one note-off per note-on');
  assert.deepEqual(out.encode(note('off', 60, 2)), [[0x82, 60, 0]]);
});

void test('a chorded gesture moves all its notes, a plain note none', () => {
  const out = new MpeOutput();
  for (const pitch of [60, 64, 67]) out.encode(note('on', pitch, 5));
  out.encode(note('on', 48, 0));
  const moved = out.encode(note('expression', 0, 5, { bend: -48 }));
  assert.deepEqual(moved, [
    [0xe1, 0, 0],
    [0xe2, 0, 0],
    [0xe3, 0, 0],
  ]);
  assert.deepEqual(out.encode(note('expression', 0, 0, { bend: 1 })), []);
});

void test('plain notes start neutral on a channel a gesture left bent', () => {
  const out = new MpeOutput();
  const used = new Set<number>();
  for (let i = 1; i <= 15; i += 1) used.add(channelOf(out.encode(note('on', 40 + i, i, { bend: 10, pressure: 1 }))));
  assert.equal(used.size, 15, 'fifteen fingers, fifteen channels, never the master');
  assert.ok(!used.has(0));
  const [[status]] = out.encode(note('off', 43, 3));
  out.encode(note('off', 42, 2));
  const reused = out.encode(note('on', 70, 0));
  assert.equal(channelOf(reused), status & 0x0f, 'the channel silent the longest is taken first');
  assert.deepEqual(reused.slice(0, -1), [
    [0xe3, 0, 0x40],
    [0xd3, 0],
    [0xb3, 74, 64],
  ]);
  // Two sequencer notes at one pitch on different channels are two notes.
  out.encode(note('on', 80, 0, {}, 3));
  assert.deepEqual(out.encode(note('off', 80, 0, {}, 4)), []);
  assert.equal(out.encode(note('off', 80, 0, {}, 3)).length, 1);
  const released = out.releaseAll();
  assert.equal(released.length, 14);
  assert.ok(released.every(([command]) => (command & 0xf0) === 0x80));
  assert.deepEqual(out.releaseAll(), []);
});

void test('a sixteenth note shares a channel instead of getting lost', () => {
  const out = new MpeOutput();
  for (let i = 1; i <= 16; i += 1) out.encode(note('on', 40 + i, i));
  assert.equal(out.releaseAll().length, 16);
});

void test('what MpeOutput sends, MpeInput reads back', () => {
  const out = new MpeOutput();
  const heard = new Map<number, NoteExpression>();
  const pitches = new Map<number, number>();
  const input = new MpeInput({
    noteOn: (id, _channel, pitch, _velocity, expression) => {
      heard.set(pitch, expression);
      pitches.set(id, pitch);
    },
    noteOff: (_id, _channel, pitch) => void heard.delete(pitch),
    expression: (id, expression) => void heard.set(pitches.get(id) ?? -1, expression),
  });
  const send = (messages: number[][]) => messages.forEach((bytes) => assert.equal(input.handle(bytes), true, String(bytes)));
  MpeOutput.begin().forEach((bytes) => input.handle(bytes));
  assert.deepEqual(input.zones(), { lower: 15, upper: 0 });
  send(out.encode(note('on', 60, 1, { bend: 0.5, pressure: 0.25, slide: 0.75 })));
  send(out.encode(note('on', 64, 2)));
  send(out.encode(note('expression', 0, 2, { bend: -7, pressure: 1, slide: 0 })));
  const close = (actual: NoteExpression | undefined, expected: NoteExpression) => {
    assert.ok(actual);
    assert.ok(Math.abs(actual.bend - expected.bend) < 0.01, `bend ${actual.bend}`);
    assert.ok(Math.abs(actual.pressure - expected.pressure) < 0.005);
    assert.ok(Math.abs(actual.slide - expected.slide) < 0.005);
  };
  close(heard.get(60), { bend: 0.5, pressure: 0.25, slide: 0.75 });
  close(heard.get(64), { bend: -7, pressure: 1, slide: 0 });
  send(out.releaseAll());
  assert.equal(heard.size, 0);
  MpeOutput.end().forEach((bytes) => input.handle(bytes));
  assert.deepEqual(input.zones(), { lower: 0, upper: 0 });
});

void test('the router sends plain notes until MPE output is on', () => {
  const router = new MidiOutputRouter();
  router.sendNote(note('on', 60, 1, { bend: 12 }, 4));
  router.sendNote(note('expression', 0, 1, { bend: 1 }));
  router.sendNote(note('off', 60, 1, {}, 4));
  assert.deepEqual(router.getLog().map((entry) => entry.bytes), [
    [0x94, 60, 100],
    [0x84, 60, 0],
  ]);
  router.clearLog();
  router.setMpe(true);
  assert.equal(router.isMpe(), true);
  router.sendNote(note('on', 60, 1, { bend: 12 }, 4), 1234);
  assert.deepEqual(router.getLog().at(-1), { time: 1234, bytes: [0x91, 60, 100] });
});
