import assert from 'node:assert/strict';
import test from 'node:test';

import { MpeInput } from '../../src/mpe/mpeInput.ts';
import { DEFAULT_MPE_SETTINGS, sanitizeMpeSettings, type MpeSettings } from '../../src/mpe/mpeSettings.ts';
import type { NoteExpression } from '../../src/mpe/noteExpression.ts';

interface Held {
  pitch: number;
  channel: number;
  velocity: number;
  expression: NoteExpression;
}

/** An engine stand-in: the notes sounding now, by note id, and every id that ever started. */
function rig(settings: Partial<MpeSettings> = {}) {
  const held = new Map<number, Held>();
  const started: number[] = [];
  const input = new MpeInput(
    {
      noteOn(noteId, channel, pitch, velocity, expression) {
        assert.ok(!held.has(noteId), 'every note-on has a new id');
        started.push(noteId);
        held.set(noteId, { pitch, channel, velocity, expression });
      },
      noteOff(noteId, _channel, pitch) {
        assert.equal(held.get(noteId)?.pitch, pitch, 'a note-off names a held note');
        held.delete(noteId);
      },
      expression(noteId, expression) {
        const note = held.get(noteId);
        assert.ok(note, 'expression names a held note');
        note.expression = expression;
      },
    },
    { ...DEFAULT_MPE_SETTINGS, ...settings },
  );
  const byPitch = (pitch: number) => {
    const found = [...held.values()].filter((note) => note.pitch === pitch);
    assert.equal(found.length, 1, `one note at ${pitch}`);
    return found[0];
  };
  /** MPE Configuration Message on channel 1 (lower) or 16 (upper). */
  const announce = (master: number, members: number) => {
    input.handle([0xb0 | master, 101, 0]);
    input.handle([0xb0 | master, 100, 6]);
    return input.handle([0xb0 | master, 6, members]);
  };
  const setBendRange = (channel: number, semitones: number) => {
    input.handle([0xb0 | channel, 100, 0]); // LSB first: the order is free
    input.handle([0xb0 | channel, 101, 0]);
    input.handle([0xb0 | channel, 6, semitones]);
  };
  return { input, held, started, byPitch, announce, setBendRange };
}

const near = (actual: number, expected: number, message?: string, tolerance = 1e-6) =>
  assert.ok(Math.abs(actual - expected) < tolerance, message ?? `${actual} is not ${expected}`);

void test('nothing is MPE until the controller says so', () => {
  const { input, held, announce } = rig();
  assert.equal(input.handle([0x91, 60, 100]), false);
  assert.equal(input.handle([0xe1, 0, 96]), false);
  assert.equal(input.handle([0xb1, 74, 90]), false, 'CC74 keeps its ordinary mapping');
  assert.equal(input.handle([0xf8]), false);
  assert.equal(input.handle([]), false);
  assert.equal(held.size, 0);
  assert.equal(announce(0, 15), true, 'the data entry of an MCM is consumed');
  assert.deepEqual(input.zones(), { lower: 15, upper: 0 });
  assert.equal(input.handle([0x91, 60, 100]), true);
  assert.equal(held.size, 1);
});

void test('bend, pressure and slide move only the note on their channel', () => {
  const { input, byPitch, announce } = rig();
  announce(0, 15);
  input.handle([0x91, 60, 127]);
  input.handle([0x92, 64, 64]);
  input.handle([0x93, 67, 1]);
  input.handle([0xe2, 0x7f, 0x7f]); // full up, the default member range
  input.handle([0xd2, 127]);
  input.handle([0xb2, 74, 0]);
  near(byPitch(64).expression.bend, 48);
  near(byPitch(64).expression.pressure, 1);
  near(byPitch(64).expression.slide, 0);
  for (const pitch of [60, 67]) {
    assert.deepEqual(byPitch(pitch).expression, { bend: 0, pressure: 0, slide: 64 / 127 }, 'the rest of the chord');
  }
  near(byPitch(60).velocity, 1);
  assert.equal(byPitch(64).channel, 0, 'the zone plays as one instrument, on its master channel');
  input.handle([0xe2, 0, 0]);
  near(byPitch(64).expression.bend, -48);
  input.handle([0xe2, 0, 64]);
  near(byPitch(64).expression.bend, 0);
});

void test('a note starts with the expression its channel was sent before it', () => {
  const { input, byPitch, announce } = rig();
  announce(0, 15);
  input.handle([0xe4, 0, 96]);
  input.handle([0xd4, 32]);
  input.handle([0xb4, 74, 100]);
  input.handle([0x94, 72, 80]);
  near(byPitch(72).expression.bend, 24, undefined, 0.005); // 4096 of the 8191 steps above centre
  near(byPitch(72).expression.pressure, 32 / 127);
  near(byPitch(72).expression.slide, 100 / 127);
});

void test('bend ranges come from RPN 0, and a manual range wins', () => {
  const { input, byPitch, announce, setBendRange } = rig();
  announce(0, 15);
  setBendRange(3, 24); // on any member channel, for all of them
  input.handle([0x91, 60, 100]);
  input.handle([0xe1, 0, 0]);
  near(byPitch(60).expression.bend, -24);
  setBendRange(1, 12);
  near(byPitch(60).expression.bend, -12, 'a new range applies to a bend already held');
  input.handle([0xe0, 0, 0]);
  near(byPitch(60).expression.bend, -14, 'the master channel bends the whole zone, ±2 by default');
  setBendRange(0, 7);
  near(byPitch(60).expression.bend, -19);
  input.configure({ ...DEFAULT_MPE_SETTINGS, bendRange: 96 });
  input.handle([0xe1, 0, 0]);
  near(byPitch(60).expression.bend, -103);
  announce(0, 15);
  assert.equal(input.bendRange(), 96);
  input.configure(DEFAULT_MPE_SETTINGS);
  assert.equal(input.bendRange(), 48, 'a configuration message sets the ranges back');
});

void test('master pressure lifts every note, and master controllers keep their mapping', () => {
  const { input, byPitch, announce } = rig();
  announce(0, 15);
  input.handle([0x91, 60, 100]);
  input.handle([0x92, 64, 100]);
  input.handle([0xd1, 100]);
  input.handle([0xd0, 50]);
  near(byPitch(60).expression.pressure, 100 / 127);
  near(byPitch(64).expression.pressure, 50 / 127);
  assert.equal(input.handle([0xb0, 74, 10]), false, 'CC74 on the master channel is the filter cutoff as before');
  assert.equal(input.handle([0xb0, 1, 10]), false);
  assert.equal(input.handle([0xb2, 1, 10]), true, 'one finger never drives a learned control');
});

void test('two zones share the channels, and the newest one wins', () => {
  const { input, byPitch, announce } = rig();
  announce(0, 7);
  announce(15, 7);
  assert.deepEqual(input.zones(), { lower: 7, upper: 7 });
  input.handle([0x97, 60, 100]);
  input.handle([0x98, 64, 100]);
  assert.equal(byPitch(60).channel, 0);
  assert.equal(byPitch(64).channel, 15);
  input.handle([0xef, 0x7f, 0x7f]);
  near(byPitch(64).expression.bend, 2);
  near(byPitch(60).expression.bend, 0, 'the other zone does not follow');
  announce(15, 10);
  assert.deepEqual(input.zones(), { lower: 4, upper: 10 });
  announce(0, 15);
  assert.deepEqual(input.zones(), { lower: 15, upper: 0 });
  announce(0, 0);
  assert.deepEqual(input.zones(), { lower: 0, upper: 0 });
  assert.equal(input.handle([0x91, 60, 100]), false, 'a zone of no members turns MPE off');
});

void test('manual zones override the controller', () => {
  const upper = rig({ input: 'upper' });
  upper.input.handle([0x90, 60, 100]);
  assert.equal(upper.byPitch(60).channel, 15);
  upper.announce(0, 15);
  assert.deepEqual(upper.input.zones(), { lower: 0, upper: 15 });
  assert.equal(upper.held.size, 1, 'an announcement that changes nothing releases nothing');

  const off = rig({ input: 'off' });
  off.announce(0, 15);
  assert.equal(off.input.handle([0x91, 60, 100]), false);
  off.input.configure(DEFAULT_MPE_SETTINGS);
  assert.deepEqual(off.input.zones(), { lower: 15, upper: 0 }, 'the announcement was remembered');
});

void test('no finger is left hanging', () => {
  const { input, held, started, announce } = rig();
  announce(0, 15);
  input.handle([0x91, 60, 100]);
  input.handle([0x91, 60, 90]); // no release in between
  assert.equal(held.size, 1);
  assert.equal(new Set(started).size, 2);
  input.handle([0x91, 60, 0]); // note-on with velocity 0 is a release
  assert.equal(held.size, 0);
  assert.equal(input.handle([0x81, 60, 0]), false, 'a key pressed before the zone was set up ends as it began');

  input.handle([0x91, 60, 100]);
  input.handle([0x92, 60, 100]);
  input.handle([0xb1, 123, 0]);
  assert.equal(held.size, 1, 'all notes off on a member channel is about that finger');
  input.handle([0xb0, 120, 0]);
  assert.equal(held.size, 0, 'and on the master channel about the zone');

  input.handle([0x91, 60, 100]);
  input.configure({ ...DEFAULT_MPE_SETTINGS, input: 'off' });
  assert.equal(held.size, 0);
  input.configure(DEFAULT_MPE_SETTINGS);
  input.handle([0x91, 60, 100]);
  announce(0, 4);
  assert.equal(held.size, 0);
  input.handle([0x91, 60, 100]);
  input.releaseAll();
  assert.equal(held.size, 0);
});

void test('stored settings are checked', () => {
  assert.deepEqual(sanitizeMpeSettings(null), DEFAULT_MPE_SETTINGS);
  assert.deepEqual(sanitizeMpeSettings({ input: 'sideways', bendRange: 1e9, output: 1 }), {
    input: 'auto',
    bendRange: 96,
    output: false,
  });
  assert.deepEqual(sanitizeMpeSettings({ input: 'upper', bendRange: 24, output: true }), {
    input: 'upper',
    bendRange: 24,
    output: true,
  });
});
