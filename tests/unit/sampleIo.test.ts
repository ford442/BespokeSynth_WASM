import assert from 'node:assert/strict';
import {
  importAudioFileDetailed,
  importStatusMessage,
  restorePatchSamples,
  type SampleImportDeps,
} from '../../src/samples/sampleIo.ts';
import { SAMPLE_HASH_PATTERN, collectSampleHashes } from '../../src/samples/opfsStore.ts';
import { missingSamplesNotice } from '../../src/patch/patchSession.ts';
import { createFakeModule } from './support/fakeModule.ts';

const file = (name: string, bytes = new Uint8Array([1, 2, 3, 4])) => ({
  name,
  arrayBuffer: async () => bytes.slice().buffer,
});

function deps(overrides: Partial<SampleImportDeps> = {}): SampleImportDeps & { puts: Array<{ hash: string; name: string; size: number }> } {
  const puts: Array<{ hash: string; name: string; size: number }> = [];
  return {
    puts,
    hash: overrides.hash ?? (async () => 'f'.repeat(64)),
    put:
      overrides.put ??
      (async (hash, buffer, name) => {
        puts.push({ hash, name, size: buffer.byteLength });
      }),
  };
}

// --- Happy path: loaded, assigned to the sampler, then persisted --------------------------------
{
  const fake = createFakeModule();
  const d = deps();
  const result = await importAudioFileDetailed(fake.module, file('kick.wav'), d);
  assert.deepEqual(result, { sampleId: 0, persisted: true });
  assert.deepEqual(fake.loaded, [{ name: 'kick.wav', size: 4 }]);
  assert.equal(fake.assigned.length, 1);
  assert.equal(fake.assigned[0].moduleId, 7, 'assigned to the existing sampler');
  assert.equal(d.puts.length, 1);
  assert.equal(d.puts[0].hash, fake.assigned[0].hash, 'stored under the hash the engine knows it by');
  assert.equal(d.puts[0].size, 4);
  assert.equal(importStatusMessage('kick.wav', result), 'Loaded kick.wav');
}

// --- OPFS failure: the sample still loads and plays this session ---------------------------------
{
  const fake = createFakeModule();
  const warn = console.warn;
  console.warn = () => undefined;
  try {
    const result = await importAudioFileDetailed(
      fake.module,
      file('snare.wav'),
      deps({
        put: async () => {
          throw new DOMException('quota', 'QuotaExceededError');
        },
      }),
    );
    assert.equal(result.sampleId, 0, 'the sample decoded and loaded');
    assert.equal(result.persisted, false);
    assert.match(result.persistError ?? '', /storage is full/i);
    assert.equal(fake.assigned.length, 1, 'and was assigned to the sampler despite the storage failure');
    const message = importStatusMessage('snare.wav', result);
    assert.match(message, /^Loaded snare\.wav/);
    assert.match(message, /not saved for later sessions/);

    // OPFS missing altogether (getDirectory undefined): same outcome.
    const second = await importAudioFileDetailed(
      createFakeModule().module,
      file('hat.wav'),
      deps({
        put: async () => {
          throw new TypeError("Cannot read properties of undefined (reading 'getDirectory')");
        },
      }),
    );
    assert.equal(second.persisted, false);
    assert.ok(second.sampleId >= 0);
  } finally {
    console.warn = warn;
  }
}

// --- Undecodable bytes: reported, never persisted, no sampler touched ----------------------------
{
  const fake = createFakeModule({ loadSample: () => -1 });
  const d = deps();
  const result = await importAudioFileDetailed(fake.module, file('notes.txt'), d);
  assert.equal(result.sampleId, -1);
  assert.equal(result.persisted, false);
  assert.equal(d.puts.length, 0, 'junk is not written to the store');
  assert.equal(fake.assigned.length, 0);
  assert.equal(importStatusMessage('notes.txt', result), 'Could not decode notes.txt');
}

// --- Heap buffers are always released ---------------------------------------------------------------
{
  const fake = createFakeModule();
  await importAudioFileDetailed(fake.module, file('a.wav'), deps());
  assert.ok(fake.freed.length >= 2, 'data and name buffers were freed');
}

// --- restorePatchSamples: reports what is missing, survives a bad entry ---------------------------
{
  const hashA = 'a'.repeat(64);
  const hashB = 'b'.repeat(64);
  const hashC = 'c'.repeat(64);
  const hashD = 'd'.repeat(64);
  const fake = createFakeModule({ loadSample: (_bytes, name) => (name === 'undecodable' ? -1 : 0) });
  const store: Record<string, { bytes: ArrayBuffer; name: string } | undefined> = {
    [hashA]: { bytes: new Uint8Array([1]).buffer, name: 'a.wav' },
    [hashC]: { bytes: new Uint8Array([3]).buffer, name: 'undecodable' },
    [hashD]: { bytes: new Uint8Array([4]).buffer, name: 'd.wav' },
  };
  const warn = console.warn;
  console.warn = () => undefined;
  try {
    const result = await restorePatchSamples(fake.module, [hashA, hashB, hashC, hashD], async (hash) => {
      if (hash === hashD) throw new Error('OPFS read failed');
      return store[hash] ?? null;
    });
    assert.deepEqual(result.restored, [hashA]);
    assert.deepEqual(result.missing, [hashB, hashC, hashD], 'absent, undecodable and unreadable all count as missing');
    assert.equal(fake.loaded.length, 2, 'the other samples were still attempted');
  } finally {
    console.warn = warn;
  }
  assert.deepEqual(await restorePatchSamples(createFakeModule().module, [], async () => null), { restored: [], missing: [] });
}

// --- Reading hashes out of a patch ---------------------------------------------------------------
{
  const good = 'ab'.repeat(32);
  assert.ok(SAMPLE_HASH_PATTERN.test(good));
  const json = JSON.stringify({
    modules: [
      { extras: { sampleHash: good } },
      { extras: { sampleHash: good } },
      { extras: { sampleHash: '../../etc/passwd' } },
      { extras: { sampleHash: 'ZZ'.repeat(32) } },
      { extras: { sampleHash: 5 } },
      { extras: { sampleHash: { toString: 'x' } } },
      { extras: null },
      null,
      {},
    ],
  });
  assert.deepEqual(collectSampleHashes(json), [good], 'only well-formed, de-duplicated hashes are used as store keys');
  assert.deepEqual(collectSampleHashes('not json'), []);
  assert.deepEqual(collectSampleHashes('{"modules": 4}'), []);
  assert.deepEqual(collectSampleHashes('{}'), []);
}

// --- Wording ---------------------------------------------------------------------------------------
assert.equal(missingSamplesNotice([]), '');
assert.match(missingSamplesNotice(['a']), /1 sample is not on this device/);
assert.match(missingSamplesNotice(['a', 'b']), /2 samples are not on this device/);

console.log('sampleIo tests passed');
