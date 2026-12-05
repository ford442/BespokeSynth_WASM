import assert from 'node:assert/strict';
import { recoveryEnabled, recoveryRequested } from '../../src/patch/startup.ts';

assert.equal(recoveryRequested('', ''), true, 'a plain visit brings back the last session');
assert.equal(recoveryRequested('?renderer=webgl&audio=sdl', ''), true, 'backend flags do not matter');
assert.equal(recoveryRequested('?patch=starter', ''), false, 'a named bundled patch wins');
assert.equal(recoveryRequested('?renderTest=1', ''), false, 'render-test scenes are deterministic');
assert.equal(recoveryRequested('?renderTest=2&audio=ring', ''), false);
assert.equal(recoveryRequested('', '#p=abc'), false, 'a share link wins');
assert.equal(recoveryRequested('', '#other=1&p=abc'), false);
assert.equal(recoveryRequested('', '#something'), true, 'an unrelated fragment is fine');
for (const off of ['0', 'false', 'off', 'FALSE']) {
  assert.equal(recoveryRequested(`?recover=${off}`, ''), false, `?recover=${off}`);
  assert.equal(recoveryEnabled(`?recover=${off}`), false);
}
assert.equal(recoveryRequested('?recover=1', ''), true);
assert.equal(recoveryEnabled(''), true);
assert.equal(recoveryEnabled('?recover=1'), true);

console.log('patchStartup tests passed');
