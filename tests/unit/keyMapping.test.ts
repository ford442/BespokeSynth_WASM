import { keyboardEventToWasmKeyCode } from '../../src/app/keyMapping.ts';
import assert from 'node:assert/strict';

function fakeKey(partial: Pick<KeyboardEvent, 'key'> & Partial<Pick<KeyboardEvent, 'code' | 'keyCode' | 'which'>>): KeyboardEvent {
  return partial as KeyboardEvent;
}

assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'a', code: 'KeyA' })), 65);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'A', code: 'KeyA' })), 65);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'Shift', code: 'ShiftLeft' })), 16);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: ' ', code: 'Space' })), 32);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'Tab', code: 'Tab' })), 9);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'Escape', code: 'Escape' })), 27);
// These characters have the codes of Delete, the arrows, Home and End.
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: '.', code: 'Period', keyCode: 190 })), 190);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: "'", code: 'Quote', keyCode: 222 })), 222);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: '%', code: 'Digit5', keyCode: 53 })), 53);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: '!', code: 'Digit1', keyCode: 49 })), 33);
assert.equal(keyboardEventToWasmKeyCode(fakeKey({ key: 'Delete', code: 'Delete', keyCode: 46 })), 46);

console.log('keyMapping tests passed');
