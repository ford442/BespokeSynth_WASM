import assert from 'node:assert/strict';
import {
  MAX_SHARE_FRAGMENT_CHARS,
  decodePatchFragment,
  encodePatchFragment,
  parsePatchFragment,
} from '../../src/samples/patchShare.ts';
import { MAX_PATCH_BYTES } from '../../src/patchStorage.ts';

const state = (extra: Record<string, unknown> = {}) =>
  JSON.stringify({ format: 'bespokesynth-wasm-state', bpm: 120, modules: [], ...extra });

const toBase64Url = (bytes: Uint8Array) => Buffer.from(bytes).toString('base64url');
const deflate = async (bytes: Uint8Array): Promise<Uint8Array> =>
  new Uint8Array(await new Response(new Blob([new Uint8Array(bytes)]).stream().pipeThrough(new CompressionStream('deflate'))).arrayBuffer());
const link = async (text: string) => `#p=${toBase64Url(await deflate(new TextEncoder().encode(text)))}`;

// --- Round trip -----------------------------------------------------------------------------------
{
  const json = state({ modules: [{ id: 1, type: 'oscillator', extras: { label: 'héllo €' } }] });
  const fragment = await encodePatchFragment(json);
  assert.match(fragment, /^p=[A-Za-z0-9_-]+$/, 'url-safe, no padding');
  const decoded = await parsePatchFragment(`#${fragment}`);
  assert.deepEqual(decoded, { status: 'ok', json });
  assert.equal(await decodePatchFragment(fragment), json, 'also without the leading #');
  assert.equal(await decodePatchFragment(`#x=1&${fragment}&y=2`), json, 'other fragment params are ignored');
}

// --- No link at all is not an error ---------------------------------------------------------------
for (const hash of ['', '#', '#other=1', '#p=']) {
  assert.deepEqual(await parsePatchFragment(hash), { status: 'none' }, `"${hash}" carries no patch`);
  assert.equal(await decodePatchFragment(hash), null);
}

// --- Malformed links are reported, never thrown ---------------------------------------------------
async function invalid(hash: string, reason: RegExp, label: string): Promise<void> {
  const result = await parsePatchFragment(hash);
  assert.equal(result.status, 'invalid', `${label}: should be invalid, got ${JSON.stringify(result).slice(0, 80)}`);
  assert.match((result as { reason: string }).reason, reason, label);
  assert.equal(await decodePatchFragment(hash), null, `${label}: decodePatchFragment gives null`);
}
await invalid('#p=!!!notbase64!!!', /base64/, 'characters outside base64url');
await invalid('#p=a', /base64/, 'a length no base64 string can have');
await invalid('#p=' + 'A'.repeat(MAX_SHARE_FRAGMENT_CHARS + 1), /too long/, 'longer than the fragment cap');
await invalid('#p=AAAA', /./, 'valid base64 that is not deflate');
await invalid(await link('not json at all'), /./, 'compressed text that is not JSON');
await invalid(await link('[1,2,3]'), /JSON object/, 'JSON that is not an object');
await invalid(await link('null'), /JSON object/, 'null');
await invalid(await link(state({ format: 'something-else' })), /not a BespokeSynth WASM patch/, 'another app format');
{
  // Invalid UTF-8 inside a deflate stream.
  const bad = await deflate(new Uint8Array([0x7b, 0xff, 0xfe, 0x7d]));
  await invalid(`#p=${toBase64Url(bad)}`, /./, 'invalid UTF-8');
}

// --- A decompression bomb is cut off, not inflated -------------------------------------------------
{
  // ~12 MB of spaces deflates to ~12 KB: far under the fragment cap, far over the patch cap.
  const bomb = `{"format":"bespokesynth-wasm-state","pad":"${' '.repeat(12 * 1024 * 1024)}"}`;
  const hash = await link(bomb);
  assert.ok(hash.length < 100_000, `the bomb itself is small (${hash.length} chars)`);
  const started = Date.now();
  await invalid(hash, /5 MB|limit/, 'a 12 MB expansion');
  assert.ok(Date.now() - started < 5000, 'rejected promptly');
  assert.ok(12 * 1024 * 1024 > MAX_PATCH_BYTES);
}

// --- Links written without CompressionStream carry plain JSON --------------------------------------
{
  const plain = toBase64Url(new TextEncoder().encode(state({ n: 7 })));
  const result = await parsePatchFragment(`#p=${plain}`);
  assert.equal(result.status, 'ok');
  assert.equal(JSON.parse((result as { json: string }).json).n, 7);
}

// --- A patch with no format field still loads (older exports) ---------------------------------------
{
  const result = await parsePatchFragment(await link(JSON.stringify({ modules: [] })));
  assert.equal(result.status, 'ok');
}

console.log('patchShare tests passed');
