import assert from 'node:assert/strict';
import {
  PatchStorage,
  MAX_PATCH_BYTES,
  describeStorageError,
  requestPersistentStorage,
  resetPersistentStorageRequest,
  validatePatchJson,
} from '../../src/patchStorage.ts';
import { FakeIndexedDb, fakeFactory } from './support/fakeIndexedDb.ts';

const patch = (extra: Record<string, unknown> = {}) =>
  JSON.stringify({ format: 'bespokesynth-wasm-state', modules: [], ...extra });

// --- validatePatchJson ---------------------------------------------------------------------------
assert.throws(() => validatePatchJson(''), /5 MB/);
assert.throws(() => validatePatchJson('not json'), SyntaxError);
assert.throws(() => validatePatchJson('[]'), /JSON object/, 'an array is not a patch');
assert.throws(() => validatePatchJson('null'), /JSON object/);
assert.throws(() => validatePatchJson(JSON.stringify({ pad: 'x'.repeat(MAX_PATCH_BYTES) })), /5 MB/);
// The limit counts bytes, not UTF-16 units: 2 MB of 3-byte characters is over it.
assert.throws(() => validatePatchJson(JSON.stringify({ pad: '€'.repeat(2 * 1024 * 1024) })), /5 MB/);
validatePatchJson(patch());

// --- Round trip, ordering, overwrite --------------------------------------------------------------
{
  const idb = new FakeIndexedDb();
  const storage = new PatchStorage(fakeFactory(idb));
  assert.deepEqual(await storage.list(), []);

  const a = await storage.save('First', patch({ n: 1 }));
  await new Promise((resolve) => setTimeout(resolve, 3));
  const b = await storage.save('  ', patch({ n: 2 }));
  assert.equal(b.name, 'Untitled patch', 'a blank name becomes the default');
  assert.notEqual(a.id, b.id);
  assert.deepEqual((await storage.list()).map((p) => p.name), ['Untitled patch', 'First'], 'newest first');

  const again = await storage.save('First v2', patch({ n: 3 }), a.id);
  assert.equal(again.id, a.id, 'saving with an id overwrites that patch');
  assert.equal((await storage.get(a.id))?.name, 'First v2');
  assert.equal(JSON.parse((await storage.get(a.id))!.json).n, 3);
  assert.equal(await storage.get('nope'), undefined);

  await storage.remove(a.id);
  assert.equal(await storage.get(a.id), undefined);
  assert.equal((await storage.list()).length, 1);
  assert.equal(idb.openConnections, 0, 'every operation closes its connection');
}

// --- Saves resolve on COMMIT, so a quota abort is an error, not "Saved" ---------------------------
{
  const idb = new FakeIndexedDb();
  const storage = new PatchStorage(fakeFactory(idb));
  idb.failCommits = 1;
  await assert.rejects(
    storage.save('Too big for the disk', patch()),
    (error: Error) => error.name === 'QuotaExceededError',
    'the request succeeded but the transaction aborted: save must reject',
  );
  assert.deepEqual(await storage.list(), [], 'nothing was written by the aborted transaction');
  assert.equal(idb.openConnections, 0, 'a failed save still closes the connection');

  // The same for the other writers.
  const kept = await storage.save('Kept', patch());
  idb.failCommits = 1;
  await assert.rejects(storage.remove(kept.id), /quota/i);
  assert.ok(await storage.get(kept.id), 'a delete that aborted deleted nothing');
  idb.failCommits = 1;
  await assert.rejects(storage.saveRecovery({ json: patch(), patchId: null, name: 'x', origin: 'new', dirty: true }));

  // And the next save works again.
  assert.equal((await storage.save('Fine', patch())).name, 'Fine');
}

// --- Validation happens before anything is written -------------------------------------------------
{
  const idb = new FakeIndexedDb();
  const storage = new PatchStorage(fakeFactory(idb));
  await assert.rejects(storage.save('bad', 'not json'));
  await assert.rejects(storage.save('huge', JSON.stringify({ pad: 'x'.repeat(MAX_PATCH_BYTES) })), /5 MB/);
  await assert.rejects(storage.saveRecovery({ json: '[]', patchId: null, name: 'x', origin: 'new', dirty: true }));
  assert.deepEqual(await storage.list(), []);
}

// --- Recovery snapshot ----------------------------------------------------------------------------
{
  const idb = new FakeIndexedDb();
  const storage = new PatchStorage(fakeFactory(idb));
  assert.equal(await storage.loadRecovery(), null);

  await storage.saveRecovery({ json: patch({ n: 1 }), patchId: 'abc', name: 'Mine', origin: 'browser', dirty: true });
  await storage.saveRecovery({ json: patch({ n: 2 }), patchId: null, name: 'Mine', origin: 'new', dirty: false });
  const recovery = await storage.loadRecovery();
  assert.equal(JSON.parse(recovery!.json).n, 2, 'one record, replaced on every write');
  assert.equal(recovery!.patchId, null);
  assert.equal(recovery!.dirty, false);
  assert.ok(recovery!.savedAt > 0);
  assert.deepEqual((await storage.list()).length, 0, 'the recovery snapshot is not a saved patch');

  await storage.clearRecovery();
  assert.equal(await storage.loadRecovery(), null);

  // A damaged record is "no snapshot", never a crash at startup.
  idb.stored('bespokesynth-wasm', 'recovery')!.set('current', { json: 42 });
  assert.equal(await storage.loadRecovery(), null);
  idb.stored('bespokesynth-wasm', 'recovery')!.set('current', { json: patch() });
  const sparse = await storage.loadRecovery();
  assert.equal(sparse!.dirty, true, 'unknown dirtiness is treated as unsaved work');
  assert.equal(sparse!.patchId, null);
}

// --- Upgrading a v1 database keeps its patches and adds the recovery store -------------------------
{
  const idb = new FakeIndexedDb();
  const old = { id: 'old-1', name: 'From v1', json: patch(), updatedAt: 5 };
  idb.seed('bespokesynth-wasm', 1, { patches: { keyPath: 'id', rows: [['old-1', old]] } });
  const storage = new PatchStorage(fakeFactory(idb));
  assert.deepEqual((await storage.list()).map((p) => p.name), ['From v1']);
  assert.deepEqual(idb.storeNames('bespokesynth-wasm').sort(), ['patches', 'recovery']);
  await storage.saveRecovery({ json: patch(), patchId: 'old-1', name: 'From v1', origin: 'browser', dirty: false });
  assert.equal((await storage.loadRecovery())?.patchId, 'old-1');
}

// --- A blocked upgrade is reported, not awaited forever ---------------------------------------------
{
  const idb = new FakeIndexedDb();
  idb.blockOpen = true;
  await assert.rejects(new PatchStorage(fakeFactory(idb)).list(), /blocked by another tab/);
}

// --- IndexedDB missing entirely (some private modes) -----------------------------------------------
await assert.rejects(new PatchStorage().list(), /IndexedDB is not available/);

// --- Error wording --------------------------------------------------------------------------------
assert.match(describeStorageError(new DOMException('x', 'QuotaExceededError')), /storage is full/i);
assert.match(describeStorageError(new DOMException('x', 'SecurityError')), /unavailable/i);
assert.equal(describeStorageError(new Error('plain')), 'plain');
assert.equal(describeStorageError('text'), 'text');

// --- navigator.storage.persist() -------------------------------------------------------------------
{
  resetPersistentStorageRequest();
  assert.equal(await requestPersistentStorage(undefined), false, 'unsupported: false, no throw');

  resetPersistentStorageRequest();
  let calls = 0;
  const granted = { persisted: async () => false, persist: async () => (calls++, true) };
  assert.equal(await requestPersistentStorage(granted), true);
  assert.equal(await requestPersistentStorage(granted), true);
  assert.equal(calls, 1, 'asked once per page load');

  resetPersistentStorageRequest();
  let asked = false;
  const already = { persisted: async () => true, persist: async () => ((asked = true), false) };
  assert.equal(await requestPersistentStorage(already), true);
  assert.equal(asked, false, 'already persistent: no prompt');

  resetPersistentStorageRequest();
  const refused = { persisted: async () => false, persist: async () => false };
  assert.equal(await requestPersistentStorage(refused), false);

  resetPersistentStorageRequest();
  const broken = {
    persisted: async () => {
      throw new Error('boom');
    },
    persist: async () => true,
  };
  assert.equal(await requestPersistentStorage(broken), false, 'a throwing storage manager is "no"');
  resetPersistentStorageRequest();
}

console.log('patchStorage tests passed');
