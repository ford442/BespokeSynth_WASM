import assert from 'node:assert/strict';
import { test } from 'node:test';
import { NotePreview, PREVIEW_MS } from '../../src/app/notePreview.ts';
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth.d.ts';

function setup(engineTakesIt: boolean) {
  const sent: number[][] = [];
  const tones = { started: 0, stopped: 0, frequency: 0 };
  const module = {
    _bespoke_preview_note: (...note: number[]) => {
      sent.push(note);
      return engineTakesIt ? 1 : 0;
    },
    _bespoke_get_note_frequency: (pitch: number) => 440 * 2 ** ((pitch - 69) / 12),
  } as unknown as BespokeSynthModule;
  const param = { value: 0, setValueAtTime: () => undefined, linearRampToValueAtTime: () => undefined, setTargetAtTime: () => undefined };
  const context = {
    state: 'running',
    currentTime: 0,
    destination: {},
    createGain: () => ({ gain: param, connect: (to: unknown) => to, disconnect: () => undefined }),
    createOscillator: () => {
      const frequency = { set value(hz: number) { tones.frequency = hz; } };
      return {
        frequency,
        connect: (to: unknown) => to,
        start: () => { tones.started += 1; },
        stop: () => { tones.stopped += 1; },
      };
    },
  } as unknown as AudioContext;
  let acquired = 0;
  const contexts = { acquire: () => { acquired += 1; return context; } };
  return { preview: new NotePreview(() => module, contexts), sent, tones, acquired: () => acquired };
}

void test('while the engine plays, a note goes out on the clip and gets its end', () => {
  const { preview, sent, tones, acquired } = setup(true);
  preview.hear(7, 60, 0.5, true);
  preview.hear(7, 62, 0.5, true);
  preview.hear(7, -1, 0, false);
  assert.deepEqual(sent, [[7, 60, 0.5, 1], [7, 60, 0, 0], [7, 62, 0.5, 1], [7, 62, 0, 0]]);
  assert.equal(tones.started, 0);
  assert.equal(acquired(), 0, 'no audio context of its own');
});

void test('otherwise a tone gives the pitch, one at a time', () => {
  const { preview, sent, tones } = setup(false);
  preview.hear(7, 69, 0.5, true);
  assert.equal(tones.frequency, 440);
  preview.hear(7, 81, 0.5, true);
  assert.deepEqual([tones.started, tones.stopped], [2, 1]);
  preview.stop();
  assert.equal(tones.stopped, 2);
  assert.equal(sent.length, 2, 'no note-off for a note the engine never had');
});

void test('a note nothing holds ends by itself', (t) => {
  t.mock.timers.enable({ apis: ['setTimeout'] });
  const { preview, sent } = setup(true);
  preview.hear(7, 60, 0.5, false);
  t.mock.timers.tick(PREVIEW_MS - 1);
  assert.equal(sent.length, 1);
  t.mock.timers.tick(1);
  assert.deepEqual(sent[1], [7, 60, 0, 0]);
});
