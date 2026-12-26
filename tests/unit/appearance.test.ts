import assert from 'node:assert/strict';
import {
  CABLE_ACTIVITIES,
  resolveCableActivity,
  resolveTheme,
  setStoredCableActivity,
  setStoredTheme,
  THEME_LABELS,
  THEMES,
} from '../../src/appearance.ts';

function memoryStorage(initial: Record<string, string> = {}) {
  const values = new Map(Object.entries(initial));
  return {
    getItem: (key: string) => values.get(key) ?? null,
    setItem: (key: string, value: string) => void values.set(key, value),
  };
}

// --- Cable activity: Full unless stored or asked for; the URL wins ---
assert.equal(resolveCableActivity('', memoryStorage()), 'full', 'the default shows the waveform');
assert.equal(resolveCableActivity('', null), 'full', 'no storage: the default');
assert.equal(resolveCableActivity('?cables=off', memoryStorage({ 'bespokesynth.cables': 'subtle' })), 'off');
assert.equal(resolveCableActivity('?cables=SUBTLE', memoryStorage()), 'subtle', 'case does not matter');
assert.equal(resolveCableActivity('?cables=loud', memoryStorage({ 'bespokesynth.cables': 'subtle' })), 'subtle');
assert.equal(resolveCableActivity('', memoryStorage({ 'bespokesynth.cables': 'nonsense' })), 'full');
{
  const storage = memoryStorage();
  setStoredCableActivity('off', storage);
  assert.equal(resolveCableActivity('', storage), 'off', 'a stored choice comes back');
}
assert.deepEqual([...CABLE_ACTIVITIES], ['off', 'subtle', 'full'], 'the index is the C++ CableActivity value');

// --- Theme: Dark unless stored or asked for ---
assert.equal(resolveTheme('', memoryStorage()), 'dark');
assert.equal(resolveTheme('?theme=contrast', memoryStorage({ 'bespokesynth.theme': 'classic' })), 'contrast');
assert.equal(resolveTheme('?theme=neon', memoryStorage({ 'bespokesynth.theme': 'classic' })), 'classic');
{
  const storage = memoryStorage();
  setStoredTheme('classic', storage);
  assert.equal(resolveTheme('', storage), 'classic');
}
assert.deepEqual([...THEMES], ['dark', 'classic', 'contrast'], 'the index is the C++ ThemePreset value');
for (const theme of THEMES) assert.ok(THEME_LABELS[theme].length > 0, `${theme} has a label`);

// A storage that throws (hardened browsers) falls back to the defaults.
const broken = {
  getItem: () => {
    throw new Error('denied');
  },
  setItem: () => {
    throw new Error('denied');
  },
};
assert.equal(resolveCableActivity('', broken), 'full');
assert.equal(resolveTheme('', broken), 'dark');
setStoredCableActivity('off', broken);
setStoredTheme('classic', broken);

console.log('appearance tests passed');
