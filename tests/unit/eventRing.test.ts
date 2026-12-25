import assert from 'node:assert/strict';
import test from 'node:test';

import {
  EVENT_EXPRESSION,
  EVENT_EXPRESSION_PRELUDE,
  EVENT_NOTE,
  EVENT_NOTE_ID_SHIFT,
  EVENT_NOTE_ON_BIT,
  EVENT_PARAM_CHANGE,
  EVENT_PENDING_GESTURES,
  EVENT_PENDING_SOFT_LIMIT,
  EVENT_RING_WORDS,
  EVENT_SCRIPT_CLEAR,
  EVENT_SCRIPT_NOTE,
  EVENT_SCRIPT_NOTE_ON_BIT,
  EVENT_WORDS,
  EventRingWriter,
  RING_DROPPED,
  RING_READ,
  createSabRing,
  eventType,
  isReleaseEvent,
  ringDrainWords,
  type SabRing,
} from '../../src/audio/engineShared.ts';

/** Drains `count` whole records, as the worklet does at the start of a quantum. */
function drainRecords(ring: SabRing, count: number): number[][] {
  const out = new Int32Array(count * EVENT_WORDS);
  const words = ringDrainWords(ring, out);
  const records: number[][] = [];
  for (let i = 0; i < words; i += EVENT_WORDS) records.push(Array.from(out.subarray(i, i + EVENT_WORDS)));
  return records;
}

const noteOn = (pitch: number) => [EVENT_NOTE, pitch | EVENT_NOTE_ON_BIT, 0, 0] as const;
const noteOff = (pitch: number) => [EVENT_NOTE, pitch, 0, 0] as const;

void test('releases are told apart from starts', () => {
  assert.equal(isReleaseEvent(...noteOff(60).slice(0, 3) as [number, number, number]), true);
  assert.equal(isReleaseEvent(EVENT_NOTE, 60 | EVENT_NOTE_ON_BIT, 0), false);
  assert.equal(isReleaseEvent(EVENT_SCRIPT_NOTE, 1, 60), true);
  assert.equal(isReleaseEvent(EVENT_SCRIPT_NOTE, 1, 60 | EVENT_SCRIPT_NOTE_ON_BIT), false);
  assert.equal(isReleaseEvent(EVENT_SCRIPT_CLEAR, 1, 0), true);
  assert.equal(isReleaseEvent(EVENT_PARAM_CHANGE, 0, 0), false);
});

void test('a full ring never loses a note-off, and keeps the order', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  const writer = new EventRingWriter(ring);
  const records = EVENT_RING_WORDS / EVENT_WORDS - 1; // one record stays empty
  for (let i = 0; i < records; i += 1) assert.ok(writer.push(...noteOn(i % 128)));
  // Full: a note-on is queued behind nothing, so it is dropped only past the soft limit; first
  // fill the queue with the releases the engine must see.
  assert.ok(writer.push(...noteOff(10)), 'release accepted while the ring is full');
  assert.ok(writer.push(...noteOn(10)), 'a later note-on queues behind the release');
  assert.ok(writer.push(...noteOff(10)));
  assert.equal(writer.pendingCount, 3);
  assert.equal(Atomics.load(ring.header, RING_DROPPED), 0, 'nothing was dropped');

  // The worklet consumes the ring; the retry writes the queue in order.
  assert.equal(drainRecords(ring, records).length, records);
  assert.equal(writer.flush(), true);
  assert.equal(writer.pendingCount, 0);
  assert.deepEqual(drainRecords(ring, 8), [Array.from(noteOff(10)), Array.from(noteOn(10)), Array.from(noteOff(10))]);
});

void test('note-ons are dropped (and counted) past the soft limit, releases are not', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  const writer = new EventRingWriter(ring);
  const records = EVENT_RING_WORDS / EVENT_WORDS - 1;
  for (let i = 0; i < records; i += 1) writer.push(...noteOn(1));
  // The first release queues; every note-on after it queues too, up to the soft limit.
  assert.ok(writer.push(...noteOff(1)));
  let dropped = 0;
  for (let i = 0; i < EVENT_PENDING_SOFT_LIMIT + 10; i += 1) if (!writer.push(...noteOn(2))) dropped += 1;
  assert.ok(dropped > 0, 'note-ons are shed under sustained pressure');
  assert.equal(Atomics.load(ring.header, RING_DROPPED), dropped);
  for (let i = 0; i < 100; i += 1) assert.ok(writer.push(...noteOff(2)), 'releases always queue');
  assert.equal(writer.pendingCount, 1 + (EVENT_PENDING_SOFT_LIMIT - 1) + 100);
});

void test('control changes bypass the queue and report a full ring', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  const writer = new EventRingWriter(ring);
  const records = EVENT_RING_WORDS / EVENT_WORDS - 1;
  for (let i = 0; i < records; i += 1) writer.push(...noteOn(3));
  writer.push(...noteOff(3));
  assert.equal(writer.push(EVENT_PARAM_CHANGE, 1, 2, 3), false, 'the caller republishes instead');
  assert.equal(writer.pendingCount, 1, 'only the release waits');
  drainRecords(ring, records);
  assert.equal(writer.push(EVENT_PARAM_CHANGE, 1, 2, 3), true);
  // push() flushes first, so the release went in ahead of the control change.
  assert.deepEqual(drainRecords(ring, 4).map((r) => r[0]), [EVENT_NOTE, EVENT_PARAM_CHANGE]);
});

void test('tick asks for another pass while records wait', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  let requests = 0;
  const writer = new EventRingWriter(ring, () => {
    requests += 1;
  });
  const records = EVENT_RING_WORDS / EVENT_WORDS - 1;
  for (let i = 0; i < records; i += 1) writer.push(...noteOn(4));
  writer.push(...noteOff(4));
  writer.push(...noteOff(5));
  assert.equal(requests, 1, 'one timer request however many are queued');
  writer.tick();
  assert.equal(requests, 2, 'ring still full: try again');
  assert.equal(Atomics.load(ring.header, RING_READ), 0);
  drainRecords(ring, records);
  writer.tick();
  assert.equal(requests, 2, 'queue empty: no more timers');
  assert.equal(drainRecords(ring, 4).length, 2);
});

const gesture = (noteId: number, value: number, flags = 0) =>
  [EVENT_EXPRESSION | flags | (noteId << EVENT_NOTE_ID_SHIFT), value, 0, 0] as const;

void test('a note id in the head changes neither the type nor what counts as a release', () => {
  const head = EVENT_NOTE | (0x7fffff << EVENT_NOTE_ID_SHIFT);
  assert.ok(head > 0, 'the largest id still fits a positive int32');
  assert.equal(eventType(head), EVENT_NOTE);
  assert.equal(isReleaseEvent(head, 60, 0), true);
  assert.equal(isReleaseEvent(head, 60 | EVENT_NOTE_ON_BIT, 0), false);
  assert.equal(isReleaseEvent(gesture(3, 0)[0], 0, 0), false);
});

void test('expression leaves half the ring to notes and keeps the latest value of each gesture', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  const writer = new EventRingWriter(ring);
  const records = EVENT_RING_WORDS / EVENT_WORDS;
  // The worklet is not reading (a suspended context): two fingers stream far more than fits.
  for (let i = 0; i < records * 2; i += 1) {
    assert.ok(writer.push(...gesture(1, i)));
    assert.ok(writer.push(...gesture(2, i)));
  }
  assert.equal(writer.pendingExpressionCount, 2);
  for (let i = 0; i < records / 2 - 1; i += 1) assert.ok(writer.push(...noteOn(i % 128)));
  assert.equal(writer.pendingCount, 0, 'notes still went straight in');
  assert.ok(writer.push(...noteOff(1)));
  assert.equal(Atomics.load(ring.header, RING_DROPPED), 0);

  assert.deepEqual(drainRecords(ring, records).at(-1), Array.from(noteOff(1)), 'and the release after them');
  assert.equal(writer.flush(), true);
  assert.deepEqual(
    drainRecords(ring, 8).sort(([a], [b]) => a - b),
    [Array.from(gesture(1, records * 2 - 1)), Array.from(gesture(2, records * 2 - 1))],
    'then where each finger is now',
  );
  assert.ok(writer.push(...gesture(1, 5)));
  assert.deepEqual(drainRecords(ring, 8), [Array.from(gesture(1, 5))], 'and back to going straight in');
});

void test('expression waiting for room is bounded, and a prelude stays with its note-on', () => {
  const ring = createSabRing(EVENT_RING_WORDS);
  const writer = new EventRingWriter(ring);
  const records = EVENT_RING_WORDS / EVENT_WORDS - 1;
  for (let i = 0; i < records; i += 1) writer.push(...noteOn(6));
  for (let id = 1; id <= EVENT_PENDING_GESTURES; id += 1) assert.equal(writer.push(...gesture(id, id)), true);
  assert.equal(writer.push(...gesture(EVENT_PENDING_GESTURES + 1, 1)), false);
  writer.push(...gesture(9, 1, EVENT_EXPRESSION_PRELUDE));
  writer.push(...noteOn(7));
  drainRecords(ring, records);
  writer.flush();
  assert.deepEqual(drainRecords(ring, 3), [
    Array.from(gesture(9, 1, EVENT_EXPRESSION_PRELUDE)),
    Array.from(noteOn(7)),
    Array.from(gesture(1, 1)),
  ]);
});
