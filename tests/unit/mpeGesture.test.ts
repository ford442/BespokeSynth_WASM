import assert from 'node:assert/strict';
import { readFileSync, writeFileSync } from 'node:fs';
import test from 'node:test';

import { MpeInput } from '../../src/mpe/mpeInput.ts';
import type { NoteExpression } from '../../src/mpe/noteExpression.ts';

const RECORDING = 'tests/fixtures/mpe-gesture.midi.json';
/** What the C++ golden render plays (loadPerformance in wasm/tests/test_expression.cpp). */
const PERFORMANCE = 'wasm/tests/golden/mpe-gesture.notes';

/**
 * The recorded gesture ([ms, ...bytes] per message, as a controller sent it) through the decoder.
 * Its output is the performance the golden render plays, so the file is the seam between the two:
 * raw MIDI in here, audio out there.
 */
void test('the recorded MPE gesture decodes to the performance the golden render plays', () => {
  const lines: string[] = [];
  const ids = new Map<number, number>();
  const time = (eventTime?: number) => ((eventTime ?? 0) / 1000).toFixed(5);
  const values = ({ bend, pressure, slide }: NoteExpression) =>
    [bend, pressure, slide].map((value) => value.toFixed(6)).join(' ');
  const input = new MpeInput({
    noteOn(noteId, channel, pitch, velocity, expression, eventTime) {
      ids.set(noteId, ids.size + 1);
      lines.push(`on ${time(eventTime)} ${ids.get(noteId)} ${channel} ${pitch} ${velocity.toFixed(6)} ${values(expression)}`);
    },
    noteOff(noteId, channel, pitch, eventTime) {
      lines.push(`off ${time(eventTime)} ${ids.get(noteId)} ${channel} ${pitch}`);
    },
    expression(noteId, expression, eventTime) {
      lines.push(`expression ${time(eventTime)} ${ids.get(noteId)} ${values(expression)}`);
    },
  });
  const recording = JSON.parse(readFileSync(RECORDING, 'utf8')) as number[][];
  for (const [ms, ...bytes] of recording) {
    const zoned = input.zones().lower > 0;
    assert.equal(input.handle(bytes, ms) || !zoned, true, `inside the zone: ${bytes.join(' ')}`);
  }
  const performance = `${lines.join('\n')}\n`;
  if (process.env.BESPOKE_UPDATE_GOLDEN === '1') writeFileSync(PERFORMANCE, performance);
  assert.equal(ids.size, 3);
  assert.equal(performance, readFileSync(PERFORMANCE, 'utf8'));
});
