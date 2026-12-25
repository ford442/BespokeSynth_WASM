import assert from 'node:assert/strict';
import { controlFromPosition, formatValue, positionFromControl, sliderSteps } from '../../src/ui/paramScale.ts';

const cutoff = { min: 20, max: 20000, integer: false, log: false };
const mix = { min: 0, max: 1, integer: false, log: false };
const unison = { min: 1, max: 7, integer: true, log: false };

// A frequency range is logarithmic even when the descriptor does not say so.
assert.equal(sliderSteps(cutoff), 1000);
assert.ok(Math.abs(controlFromPosition(cutoff, 500) - Math.sqrt(20 * 20000)) < 1e-6);
assert.equal(positionFromControl(cutoff, 20), 0);
assert.equal(positionFromControl(cutoff, 1e9), 1000);

assert.equal(controlFromPosition(mix, positionFromControl(mix, 0.5)), 0.5);
assert.equal(sliderSteps(unison), 6);
assert.equal(controlFromPosition(unison, 2), 3);

// Every position survives the round trip, so an arrow press never sticks.
for (const control of [cutoff, mix, unison]) {
  for (let position = 0; position <= sliderSteps(control); position += 1) {
    assert.equal(positionFromControl(control, controlFromPosition(control, position)), position);
  }
}

assert.equal(formatValue(cutoff, 1000.4), '1000');
assert.equal(formatValue(mix, 0.5), '0.50');
assert.equal(formatValue(unison, 3), '3');
