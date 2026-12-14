import assert from 'node:assert/strict';
import { test } from 'node:test';
import { WHEEL_PAN_LATCH_MS, WheelClassifier, isCanvasCommand, looksLikePatchJson, typedCharacter } from '../../src/app/canvasEditing.ts';

const keys = { ctrlKey: false, metaKey: false, altKey: false, shiftKey: false };

void test('typed characters are single code points without Ctrl or Cmd', () => {
  assert.equal(typedCharacter({ ...keys, key: 'a' }), 'a');
  assert.equal(typedCharacter({ ...keys, shiftKey: true, key: '?' }), '?');
  assert.equal(typedCharacter({ ...keys, altKey: true, key: 'é' }), 'é');
  assert.equal(typedCharacter({ ...keys, key: '😀' }), '😀');
  assert.equal(typedCharacter({ ...keys, key: 'Enter' }), null);
  assert.equal(typedCharacter({ ...keys, key: 'Backspace' }), null);
  assert.equal(typedCharacter({ ...keys, ctrlKey: true, key: 'a' }), null);
  assert.equal(typedCharacter({ ...keys, metaKey: true, key: 'c' }), null);
});

void test('canvas commands take Ctrl/Cmd shortcuts from the browser, but not copy or paste', () => {
  for (const code of ['KeyA', 'KeyD', 'KeyF', 'KeyK', 'KeyY', 'KeyZ']) {
    assert.ok(isCanvasCommand({ ...keys, ctrlKey: true, code, key: code.slice(3).toLowerCase() }), code);
    assert.ok(isCanvasCommand({ ...keys, metaKey: true, code, key: code.slice(3).toLowerCase() }), code);
  }
  assert.ok(isCanvasCommand({ ...keys, code: 'Slash', key: '/' }));
  assert.equal(isCanvasCommand({ ...keys, ctrlKey: true, code: 'KeyC', key: 'c' }), false);
  assert.equal(isCanvasCommand({ ...keys, ctrlKey: true, code: 'KeyV', key: 'v' }), false);
  assert.equal(isCanvasCommand({ ...keys, code: 'KeyA', key: 'a' }), false);
});

void test('mouse wheels and pinches zoom, trackpad scrolls pan for the whole gesture', () => {
  const wheel = new WheelClassifier();
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 100, deltaMode: 0, ctrlKey: false }, 0), 'zoom');
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 3, deltaMode: 1, ctrlKey: false }, 10), 'zoom');
  assert.equal(wheel.classify({ deltaX: 0, deltaY: -4.5, deltaMode: 0, ctrlKey: true }, 20), 'zoom');

  assert.equal(wheel.classify({ deltaX: 2, deltaY: 12, deltaMode: 0, ctrlKey: false }, 1000), 'pan');
  // Vertical-only events inside the same gesture keep panning...
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 30, deltaMode: 0, ctrlKey: false }, 1100), 'pan');
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 30, deltaMode: 0, ctrlKey: false }, 1100 + WHEEL_PAN_LATCH_MS - 1), 'pan');
  // ...until it pauses.
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 100, deltaMode: 0, ctrlKey: false }, 5000), 'zoom');
  // Momentum: small fractional deltas.
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 1.25, deltaMode: 0, ctrlKey: false }, 9000), 'pan');
  // A pinch ends a pan gesture at once.
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 2, deltaMode: 0, ctrlKey: true }, 9010), 'zoom');
  assert.equal(wheel.classify({ deltaX: 0, deltaY: 100, deltaMode: 0, ctrlKey: false }, 9020), 'zoom');
});

void test('only patch-shaped clipboard text pastes as modules', () => {
  assert.ok(looksLikePatchJson('  {"version": 5, "modules": []}'));
  assert.equal(looksLikePatchJson('hello'), false);
  assert.equal(looksLikePatchJson('{"a": 1}'), false);
  assert.equal(looksLikePatchJson('[{"modules": []}]'), false);
});
