import assert from 'node:assert/strict';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { versionedAssetUrl, WASM_SCRIPT_PATH } from '../../src/app/assetUrl.ts';

const { wasmPreloads } = createRequire(import.meta.url)('../../scripts/wasm-preloads.cjs') as {
  wasmPreloads: (directory: string, version: string) => string;
};

function withBuild(files: string[], check: (directory: string) => void): void {
  const directory = mkdtempSync(join(tmpdir(), 'bespoke-preload-'));
  try {
    for (const file of files) writeFileSync(join(directory, file), '');
    check(directory);
  } finally {
    rmSync(directory, { recursive: true });
  }
}

void test('the UI module is preloaded from the addresses the loader asks for', () => {
  withBuild(['BespokeSynthWASM.js', 'BespokeSynthWASM.wasm', 'BespokeSynthWASM.data', 'BespokeSynthWASM_audio.wasm'], (directory) => {
    const page = 'https://example.test/synth/';
    const urls = [...wasmPreloads(directory, 'abc123').matchAll(/href="([^"]+)"/g)].map((m) => new URL(m[1], page).href);
    const script = versionedAssetUrl(WASM_SCRIPT_PATH, page, 'abc123');
    assert.deepEqual(urls, [
      script,
      versionedAssetUrl('BespokeSynthWASM.wasm', script, 'abc123'),
      versionedAssetUrl('BespokeSynthWASM.data', script, 'abc123'),
    ]);
  });
});

void test('a build without the WASM module preloads nothing', () => {
  withBuild([], (directory) => assert.equal(wasmPreloads(directory, 'abc123'), ''));
});
