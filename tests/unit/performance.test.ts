import assert from 'node:assert/strict';
import type { OutlineControl } from '../../src/app/outline.ts';
import { formatPosition, meterLevel, slotLabel } from '../../src/app/performance.ts';
import { ScreenWakeLock, type WakeLockHost } from '../../src/app/wakeLock.ts';
import { dragPosition, isToggle, valueText } from '../../src/ui/performanceKnob.ts';
import { sliderSteps } from '../../src/ui/paramScale.ts';

// Position and meter.
assert.equal(formatPosition(0), '1.1');
assert.equal(formatPosition(7.99), '2.4');
assert.equal(formatPosition(8), '3.1');
assert.equal(formatPosition(-1), '1.1');
assert.equal(meterLevel(0), 0);
assert.equal(meterLevel(NaN), 0);
assert.equal(meterLevel(1), 1);
assert.equal(meterLevel(4), 1);
assert.ok(Math.abs(meterLevel(10 ** (-30 / 20)) - 0.5) < 1e-9, '-30 dB is halfway up');

const slot = { filled: true, name: '', color: '#fff', colorIndex: 0, count: 3 };
assert.equal(slotLabel(slot, 4), 'Slot 5');
assert.equal(slotLabel({ ...slot, name: 'Drop' }, 4), 'Drop');

// Dragging a control.
const control = (over: Partial<OutlineControl>): OutlineControl => ({
  name: 'x', label: 'X', min: 0, max: 1, value: 0, integer: false, log: false, choices: [], ...over,
});
const level = control({});
assert.equal(dragPosition(level, 0, 220), sliderSteps(level), 'the full drag is the full range');
assert.equal(dragPosition(level, 100, 0), 100, 'touching a control does not move it');
assert.equal(dragPosition(level, 0, -50), 0);
const wave = control({ integer: true, max: 3, choices: ['sine', 'saw', 'square', 'tri'] });
assert.equal(dragPosition(wave, 0, 28), 1, 'a choice steps every 28 px');
assert.equal(valueText(wave, 2), 'square');
const toggle = control({ integer: true });
assert.ok(isToggle(toggle) && !isToggle(level) && !isToggle(wave));
assert.equal(valueText(toggle, 1), 'On');
assert.equal(valueText(level, 0.5), '0.50');

// The wake lock: one request at a time, let go when unwanted, asked for again when the tab returns.
const settle = () => new Promise((resolve) => setTimeout(resolve, 0));
let visible = true;
let refuse = false;
const sentinels: Array<{ released: boolean; drop: () => void }> = [];
const host: WakeLockHost = {
  isVisible: () => visible,
  request: () => {
    if (refuse) return Promise.reject(new Error('low battery'));
    let onRelease = () => {};
    const entry = { released: false, drop: () => onRelease() };
    sentinels.push(entry);
    return Promise.resolve({
      release: () => {
        entry.released = true;
        onRelease();
        return Promise.resolve();
      },
      addEventListener: (_type: 'release', listener: () => void) => {
        onRelease = listener;
      },
    });
  },
};
const asked = (): number => sentinels.length;
const lock = new ScreenWakeLock(host);
lock.setWanted(true);
lock.setWanted(true);
lock.update();
await settle();
assert.equal(asked(), 1);
assert.ok(lock.isHeld());

visible = false;
sentinels[0].drop(); // the browser lets go of a hidden tab's lock
lock.update();
await settle();
assert.ok(!lock.isHeld() && asked() === 1);
visible = true;
lock.update();
await settle();
assert.ok(lock.isHeld() && asked() === 2);
lock.setWanted(false);
await settle();
assert.ok(!lock.isHeld() && sentinels[1].released);

lock.setWanted(true);
lock.setWanted(false); // before the browser answered
await settle();
await settle();
assert.ok(!lock.isHeld() && sentinels[2].released, 'a lock granted too late is let go');

refuse = true;
lock.setWanted(true);
await settle();
assert.ok(!lock.isHeld());

const none = new ScreenWakeLock({ request: null, isVisible: () => true });
none.setWanted(true);
assert.ok(!none.isHeld());

console.log('performance tests passed');
