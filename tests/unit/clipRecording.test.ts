import assert from 'node:assert/strict';
import { CLIP_RECORD_BATCH, ClipRecordPump, type ClipRecordSource } from '../../src/app/clipRecording.ts';
import { CLIP_RECORD_WORDS } from '../../src/audio/engineShared.ts';
import { FIRST_CLIP_NOTE_ID, nextNoteId } from '../../src/mpe/noteExpression.ts';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth.d.ts';

/** Stands in for the WASM module: `own` records wait in its engine, `taken` lists what the canvas got. */
function fakeModule() {
  const heap = new Uint8Array(64 + CLIP_RECORD_BATCH * CLIP_RECORD_WORDS * 4);
  const state = { own: 0, taken: [] as number[], calls: 0, freed: 0, memory: true };
  const module = {
    HEAPU8: heap,
    _malloc: () => (state.memory ? 64 : 0),
    _free: () => (state.freed += 1),
    _bespoke_pump_clip_records: (ptr: number, count: number) => {
      state.calls += 1;
      const words = new Int32Array(heap.buffer, count > 0 ? ptr : 0, count * CLIP_RECORD_WORDS);
      for (let i = 0; i < count; i += 1) state.taken.push(words[i * CLIP_RECORD_WORDS]);
      const own = Math.min(state.own, CLIP_RECORD_BATCH);
      state.own -= own;
      return count + own;
    },
  } as unknown as BespokeSynthModule;
  return { module, state };
}

function fakeRing(count: number): ClipRecordSource & { waiting: number[] } {
  const waiting = Array.from({ length: count }, (_, i) => i + 1);
  return {
    waiting,
    drain(out) {
      const batch = waiting.splice(0, out.length / CLIP_RECORD_WORDS);
      batch.forEach((first, i) => out.fill(first, i * CLIP_RECORD_WORDS, (i + 1) * CLIP_RECORD_WORDS));
      return batch.length;
    },
  };
}

// The engine in this module: the canvas takes its records itself, a full batch asks again.
{
  const { module, state } = fakeModule();
  const pump = new ClipRecordPump(() => module);
  assert.equal(pump.tick(), 0);
  state.own = CLIP_RECORD_BATCH + 3;
  state.calls = 0;
  assert.equal(pump.tick(), CLIP_RECORD_BATCH + 3);
  assert.equal(state.calls, 2);
  assert.equal(new ClipRecordPump(() => null).tick(), 0);
}

// The worklet's ring: everything in it reaches the canvas, in order, over several batches.
{
  const { module, state } = fakeModule();
  const ring = fakeRing(CLIP_RECORD_BATCH * 2 + 5);
  const pump = new ClipRecordPump(() => module);
  pump.setSource(ring);
  assert.equal(pump.tick(), CLIP_RECORD_BATCH * 2 + 5);
  assert.deepEqual(state.taken, Array.from({ length: CLIP_RECORD_BATCH * 2 + 5 }, (_, i) => i + 1));

  // Without memory they stay in the ring for the next poll.
  const poor = fakeModule();
  const waiting = fakeRing(4);
  const later = new ClipRecordPump(() => poor.module);
  later.setSource(waiting);
  poor.state.memory = false;
  assert.equal(later.tick(), 0);
  assert.equal(waiting.waiting.length, 4);
  poor.state.memory = true;
  assert.equal(later.tick(), 4);

  // Leaving an engine, or stopping, keeps what was played last.
  ring.waiting.push(77);
  pump.setSource(null);
  assert.equal(state.taken.at(-1), 77);
  pump.setSource(ring);
  ring.waiting.push(78);
  pump.stop();
  assert.equal(state.taken.at(-1), 78);
  assert.equal(state.freed, 1);
}

// A live gesture never has the id of a note that a clip plays.
{
  let highest = 0;
  for (let i = 0; i < FIRST_CLIP_NOTE_ID + 10; i += 1) highest = Math.max(highest, nextNoteId());
  assert.equal(highest, FIRST_CLIP_NOTE_ID - 1);
}
