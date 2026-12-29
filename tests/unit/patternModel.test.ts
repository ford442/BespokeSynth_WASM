import assert from 'node:assert/strict';
import { test } from 'node:test';
import type { OutlineStepRow } from '../../src/app/outline.ts';
import {
  ClipPattern,
  PAGE_COLUMNS,
  StepPattern,
  pageCount,
  parseClip,
  pitchName,
  type ClipData,
} from '../../src/ui/patternModel.ts';

const row = (label: string, steps: number, ...values: number[]): OutlineStepRow => ({
  label,
  cell: 'step',
  steps,
  words: values.map((value, i) => ({ name: `${label.toLowerCase()}${'abcd'[i]}`, value })),
});

void test('steps: cells, words and pages', () => {
  const written: Array<[string, number]> = [];
  const pattern = new StepPattern([row('Kick', 24, 0x0011, 0x0001), row('Hat', 8, 0x0080)], (name, value) => written.push([name, value]));
  assert.equal(pattern.columns, 24);
  assert.equal(pageCount(pattern), 2);
  assert.equal(pattern.pageLabel(1), 'Steps 17 to 24');
  assert.equal(pattern.cell(0, 4).label, 'Kick, step 5, on');
  assert.equal(pattern.cell(0, 16).on, true, 'the first bit of the second word');
  assert.deepEqual(pattern.cell(1, 8), { on: false, held: false, enabled: false, label: 'Hat, step 9, not used' });

  assert.equal(pattern.toggle(0, 17), 'Kick, step 18 on');
  assert.equal(pattern.toggle(1, 7), 'Hat, step 8 off');
  assert.equal(pattern.toggle(1, 9), null, 'a cell past the row is not written');
  assert.deepEqual(written, [['kickb', 0x0003], ['hata', 0]]);
});

void test('steps: next and previous in time, then from the top row down', () => {
  const pattern = new StepPattern([row('Kick', 16, 0x0101), row('Snare', 16, 0x0100)], () => undefined);
  assert.deepEqual(pattern.next(0, 0, 1), { row: 0, column: 8 });
  assert.deepEqual(pattern.next(0, 8, 1), { row: 1, column: 8 });
  assert.equal(pattern.next(1, 8, 1), null);
  assert.deepEqual(pattern.next(0, 8, -1), { row: 0, column: 0 });
});

const rowOf = (pitch: number): number => 127 - pitch;

function clipPattern(notes: ClipData['notes'], length = 8) {
  const state = { clip: { length, notes } as ClipData, writes: 0 };
  const make = () =>
    new ClipPattern(state.clip, (text) => {
      const clip = parseClip(text);
      assert.ok(clip);
      state.clip = clip;
      state.writes += 1;
    });
  return { state, make };
}

void test('notes: what a cell says', () => {
  const pattern = clipPattern([[0, 1, 60, 0.5], [2.5, 0.25, 64, 1]]).make();
  assert.equal(pattern.columns, 32);
  assert.equal(pattern.firstRow(), rowOf(60));
  assert.equal(pattern.rowLabel(rowOf(60)), 'C4');
  assert.equal(pitchName(0), 'C-1');
  assert.equal(pattern.cell(rowOf(60), 0).label, 'C4, bar 1 beat 1, note, 1 beat, velocity 64');
  assert.equal(pattern.cell(rowOf(60), 2).held, true);
  assert.equal(pattern.cell(rowOf(60), 4).label, 'C4, bar 1 beat 2, empty');
  assert.equal(pattern.cell(rowOf(64), 10).on, true);
  assert.equal(clipPattern([[40, 1, 60, 0.5]]).make().columns, 161, 'notes past the end can be reached');
});

void test('notes: add, delete, change and move', () => {
  const { state, make } = clipPattern([[0, 1, 60, 0.5, 2, 0.1, 0.2]]);
  assert.equal(make().toggle(rowOf(67), 4), 'G4 added');
  assert.deepEqual(state.clip.notes[1], [1, 0.25, 67, 0.8]);
  assert.equal(make().adjust(rowOf(60), 0, 1, 0), '1.25 beats');
  assert.equal(make().adjust(rowOf(60), 0, 0, 1), 'velocity 69');
  assert.deepEqual(make().move(rowOf(60), 0, -2, 4), { row: rowOf(62), column: 4 });
  assert.deepEqual(state.clip.notes[0].slice(0, 3), [1, 1.25, 62]);
  assert.deepEqual(state.clip.notes[0].slice(4), [2, 0.1, 0.2], 'its expression comes along');
  assert.equal(make().toggle(rowOf(62), 4), 'D4 deleted');
  assert.equal(state.clip.notes.length, 1);

  const writes = state.writes;
  assert.equal(make().adjust(rowOf(30), 0, 1, 0), null);
  assert.equal(make().move(rowOf(67), 4, 0, -5), null, 'not before the start');
  assert.equal(state.writes, writes, 'nothing to change writes nothing');
  make().adjust(rowOf(67), 4, -1, 0);
  assert.equal(state.clip.notes[0][1], 0.25, 'a sixteenth is the shortest');
});

void test('notes: next and previous, and a full clip', () => {
  const pattern = clipPattern([[0, 1, 60, 0.5], [0, 1, 64, 0.5], [6, 1, 50, 0.5]]).make();
  assert.deepEqual(pattern.next(rowOf(64), 0, 1), { row: rowOf(60), column: 0 });
  assert.deepEqual(pattern.next(rowOf(60), 0, 1), { row: rowOf(50), column: 24 });
  assert.equal(pattern.next(rowOf(64), 0, -1), null);

  const notes: ClipData['notes'] = Array.from({ length: 16384 }, (_, i) => [i * 0.25, 0.25, 60, 0.5]);
  const full = clipPattern(notes, 4096);
  assert.match(full.make().toggle(0, 0) ?? '', /holds 16384 notes/);
  assert.equal(full.state.writes, 0);
  assert.equal(pageCount(full.make()), 16384 / PAGE_COLUMNS);
});

void test('text that is no clip is refused', () => {
  for (const text of ['', 'null', '[]', '{"length":4}', '{"notes":[]}', '{']) assert.equal(parseClip(text), null);
});
