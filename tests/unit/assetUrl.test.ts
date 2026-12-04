import assert from 'node:assert/strict';
import { test } from 'node:test';
import { versionedAssetUrl } from '../../src/app/assetUrl.ts';

void test('versions assets under a subpath without copying page query parameters', () => {
  assert.equal(
    versionedAssetUrl('wasm/BespokeSynthWASM.js', 'https://example.test/synth/?renderer=webgl', 'abc123'),
    'https://example.test/synth/wasm/BespokeSynthWASM.js?v=abc123',
  );
  assert.equal(
    versionedAssetUrl('BespokeSynthWASM.wasm?other=1', 'https://example.test/synth/wasm/BespokeSynthWASM.js?v=abc123', 'abc123'),
    'https://example.test/synth/wasm/BespokeSynthWASM.wasm?other=1&v=abc123',
  );
});

void test('replaces an existing version and leaves unversioned test builds usable', () => {
  assert.equal(versionedAssetUrl('audio/player.js?v=old', 'https://example.test/', 'new'), 'https://example.test/audio/player.js?v=new');
  assert.equal(versionedAssetUrl('audio/player.js', 'https://example.test/'), 'https://example.test/audio/player.js');
});
