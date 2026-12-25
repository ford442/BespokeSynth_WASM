import assert from 'node:assert/strict';
import test from 'node:test';

import type { NoteExpression } from '../../src/mpe/noteExpression.ts';
import { TOUCH_KEY_COUNT, TouchKeys, pointerPressure, touchKeyAt, touchKeys } from '../../src/mpe/touchKeys.ts';

function rig() {
  const log: Array<{ type: 'on' | 'off' | 'move'; id: number; pitch?: number; channel?: number; e?: NoteExpression }> = [];
  const player = { basePitch: 60, velocity: 0.8, channel: 2 };
  const touch = new TouchKeys(
    {
      noteOn: (id, channel, pitch, _velocity, e) => log.push({ type: 'on', id, pitch, channel, e }),
      noteOff: (id, channel, pitch) => log.push({ type: 'off', id, pitch, channel }),
      expression: (id, e) => log.push({ type: 'move', id, e }),
    },
    () => player,
  );
  return { touch, log, player };
}

const near = (actual: number | undefined, expected: number) =>
  assert.ok(actual !== undefined && Math.abs(actual - expected) < 1e-9, `${actual} is not ${expected}`);

void test('the keys are a piano', () => {
  const keys = touchKeys();
  assert.equal(keys.length, TOUCH_KEY_COUNT);
  assert.deepEqual(
    keys.filter((key) => key.black).map((key) => key.offset),
    [1, 3, 6, 8, 10, 13, 15, 18, 20, 22],
  );
  const last = keys[keys.length - 1];
  near(last.x + last.width, 1);
  const white = keys[0].width;
  assert.equal(touchKeyAt(keys, white * 0.5, 0.9)?.offset, 0);
  assert.equal(touchKeyAt(keys, white, 0.1)?.offset, 1, 'a black key lies over the two white ones');
  assert.equal(touchKeyAt(keys, white * 1.01, 0.9)?.offset, 2, 'and ends above their lower part');
  assert.equal(touchKeyAt(keys, 1.2, 0.5), null);
});

void test('a pointer is one note: pressure presses, up the key slides, sideways bends', () => {
  const { touch, log } = rig();
  const white = touch.keys[0].width;
  assert.equal(touch.down({ id: 7, type: 'pen', x: white * 0.5, y: 0.75, pressure: 0.2 }), true);
  assert.equal(log[0].pitch, 60);
  assert.deepEqual(log[0].e, { bend: 0, pressure: 0.2, slide: 0.25 });
  touch.move({ id: 7, type: 'pen', x: white * 0.6, y: 0.5, pressure: 0.9 });
  assert.deepEqual(log[1].e, { bend: 0, pressure: 0.9, slide: 0.5 }, 'a wobble does not detune');
  touch.move({ id: 7, type: 'pen', x: white * 7.75, y: -1, pressure: 0.9 });
  near(log[2].e?.bend, 12); // seven white keys on, past the dead zone
  near(log[2].e?.slide, 1);
  touch.move({ id: 8, type: 'pen', x: 0, y: 0, pressure: 1 });
  assert.equal(log.length, 3, 'a pointer that is not down plays nothing');
  touch.up(7);
  touch.up(7);
  assert.deepEqual(log.slice(3), [{ type: 'off', id: log[0].id, pitch: 60, channel: 2 }]);
});

void test('each finger has its own id, and releases the note it started', () => {
  const { touch, log, player } = rig();
  const at = (offset: number) => touch.keys[offset].x + touch.keys[offset].width / 2;
  touch.down({ id: 1, type: 'touch', x: at(0), y: 0.9, pressure: 0 });
  touch.down({ id: 2, type: 'touch', x: at(0), y: 0.9, pressure: 0 });
  assert.notEqual(log[0].id, log[1].id);
  assert.deepEqual(touch.heldPitches(), [60, 60]);
  player.basePitch = 72;
  player.channel = 5;
  touch.up(1);
  assert.deepEqual(log[2], { type: 'off', id: log[0].id, pitch: 60, channel: 2 }, 'whatever octave is shown by now');
  touch.releaseAll();
  assert.deepEqual(touch.heldPitches(), []);
  player.basePitch = 120;
  assert.equal(touch.down({ id: 3, type: 'touch', x: at(12), y: 0.9, pressure: 0 }), false, 'no key above 127');
});

void test('a finger that cannot be weighed plays at half pressure', () => {
  assert.equal(pointerPressure('touch', 0), 0.5);
  assert.equal(pointerPressure('mouse', 0.5), 0.5);
  assert.equal(pointerPressure('pen', 0), 0);
  assert.equal(pointerPressure('pen', 0.75), 0.75);
});
