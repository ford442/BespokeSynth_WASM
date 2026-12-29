import assert from 'node:assert/strict';
import { computeCanvasSize, deviceBoxAgrees } from '../../src/app/canvasSize.ts';
import { getRenderTestScene } from '../../src/rendererMode.ts';
import {
  colorModeCode,
  colorModeFromCode,
  resolveColorMode,
  setStoredColorMode,
  supportedColorModes,
} from '../../src/colorMode.ts';
import {
  RENDER_SCALES,
  resolveRenderScale,
  resolveRenderScalePreference,
  setStoredRenderScale,
} from '../../src/renderScale.ts';

const base = { cssWidth: 1164, cssHeight: 600, devicePixelRatio: 1.1, deviceBox: null, scale: 1.1, maxDimension: 0 };

// --- The browser's own box wins: 1164 * 1.1 rounds to 1280, but this one was snapped to 1281 ---
{
  const size = computeCanvasSize({ ...base, deviceBox: { width: 1281, height: 659 } });
  assert.deepEqual([size.pixelWidth, size.pixelHeight], [1281, 659]);
  assert.equal(size.pixelRatio, 1.1);
  assert.deepEqual([size.cssWidth, size.cssHeight], [1164, 600], 'layout stays in CSS pixels');
}

// --- A box is believed only within a pixel of the fractional CSS box times the ratio ---
{
  const css = { width: 1163.5, height: 618 };
  assert.ok(deviceBoxAgrees({ width: 1280, height: 680 }, css, 1.1));
  assert.ok(deviceBoxAgrees({ width: 3491, height: 1854 }, css, 3), 'snapped by half a pixel at 300 %');
  assert.ok(!deviceBoxAgrees({ width: 1163, height: 618 }, css, 1.1), 'reported in CSS pixels');
  assert.ok(!deviceBoxAgrees({ width: 1280, height: 618 }, css, 1.1), 'one side is enough');
}

// --- No box (Safari, or stale after a ratio change): CSS size times ratio ---
{
  const size = computeCanvasSize(base);
  assert.deepEqual([size.pixelWidth, size.pixelHeight], [1280, 660]);
}

// --- Another render scale ignores the box ---
{
  const size = computeCanvasSize({ ...base, deviceBox: { width: 1281, height: 659 }, scale: 2 });
  assert.deepEqual([size.pixelWidth, size.pixelHeight, size.pixelRatio], [2328, 1200, 2]);
}

// --- The GPU's limit shrinks both sides alike ---
{
  const size = computeCanvasSize({
    cssWidth: 5000,
    cssHeight: 1000,
    devicePixelRatio: 2,
    deviceBox: { width: 10000, height: 2000 },
    scale: 2,
    maxDimension: 8192,
  });
  assert.equal(size.pixelWidth, 8192);
  assert.equal(size.pixelHeight, 1638);
  assert.ok(Math.abs(size.pixelRatio - 1.6384) < 1e-9);
}

// --- A collapsed container still has a pixel ---
{
  const size = computeCanvasSize({ ...base, cssWidth: 0, cssHeight: 0, scale: 1 });
  assert.deepEqual([size.pixelWidth, size.pixelHeight], [1, 1]);
}

// --- Render scale: Auto follows the display except on phones with a ratio of 3 or more ---
assert.equal(resolveRenderScale('auto', 1.25, false), 1.25);
assert.equal(resolveRenderScale('auto', 2, true), 2);
assert.equal(resolveRenderScale('auto', 3, true), 2);
assert.equal(resolveRenderScale('auto', 3.5, true), 2);
assert.equal(resolveRenderScale('auto', 3, false), 3, 'a desktop zoomed to 300 % keeps its pixels');
assert.equal(resolveRenderScale('native', 3, true), 3);
assert.equal(resolveRenderScale('1.5', 3, true), 1.5);
assert.equal(resolveRenderScale('2', 1, false), 2, 'supersampling is allowed');
assert.equal(resolveRenderScale('native', 0, false), 1);

// --- Preference: URL, then storage, then Auto ---
{
  const values = new Map<string, string>();
  const storage = {
    getItem: (key: string) => values.get(key) ?? null,
    setItem: (key: string, value: string) => void values.set(key, value),
  };
  assert.equal(resolveRenderScalePreference('', storage), 'auto');
  for (const scale of RENDER_SCALES) {
    setStoredRenderScale(scale, storage);
    assert.equal(resolveRenderScalePreference('', storage), scale);
  }
  setStoredRenderScale('2', storage);
  assert.equal(resolveRenderScalePreference('?scale=1.5x', storage), '1.5');
  assert.equal(resolveRenderScalePreference('?scale=99', storage), '2', 'an unknown value is ignored');
  assert.equal(resolveRenderScalePreference('?scale=native', null), 'native');
}

// --- Colour mode is opt-in: the address wins, then what Settings stored ---
{
  const values = new Map<string, string>();
  const storage = {
    getItem: (key: string) => values.get(key) ?? null,
    setItem: (key: string, value: string) => void values.set(key, value),
  };
  assert.equal(resolveColorMode('', storage), 'srgb');
  setStoredColorMode('hdr', storage);
  assert.equal(resolveColorMode('', storage), 'hdr');
  assert.equal(resolveColorMode('?color=p3', storage), 'p3');
  assert.equal(resolveColorMode('?color=srgb', storage), 'srgb');
  assert.equal(resolveColorMode('?color=rec2020', storage), 'hdr', 'an unknown value is ignored');
}
assert.deepEqual(supportedColorModes(() => false), ['srgb']);
assert.deepEqual(supportedColorModes((query) => query === '(color-gamut: p3)'), ['srgb', 'p3']);
assert.deepEqual(supportedColorModes(() => true), ['srgb', 'p3', 'hdr']);
assert.equal(resolveColorMode(''), 'srgb');
assert.equal(resolveColorMode('?color=p3'), 'p3');
assert.equal(resolveColorMode('?color=HDR'), 'hdr');
assert.equal(resolveColorMode('?color=rec2020'), 'srgb');
for (const mode of ['srgb', 'p3', 'hdr'] as const) assert.equal(colorModeFromCode(colorModeCode(mode)), mode);

// --- Render-test scenes ---
assert.equal(getRenderTestScene(''), 0);
assert.equal(getRenderTestScene('?renderTest'), 1);
assert.equal(getRenderTestScene('?renderTest=1'), 1);
assert.equal(getRenderTestScene('?renderTest=2'), 2);
assert.equal(getRenderTestScene('?renderTest=3'), 3);

console.log('canvasSize tests passed');
