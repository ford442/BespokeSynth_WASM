import assert from 'node:assert/strict';
import {
  DEFAULT_PATCH_NAME,
  PatchSession,
  PatchSessionController,
  type PatchFileContent,
} from '../../src/patch/patchSession.ts';
import type { ShareDecodeResult } from '../../src/samples/patchShare.ts';
import { MemoryHost, MemoryStore, SAMPLE_A, SAMPLE_B, statePatch, withSample } from './support/memoryHost.ts';

const recovered = (store: MemoryStore) => store.recovery;
const warn = console.warn;
const error = console.error;
console.warn = () => undefined;
console.error = () => undefined;

function setup(
  options: {
    initial?: string;
    confirm?: (message: string) => boolean;
    normalize?: (json: string) => string;
    samples?: string[];
    share?: ShareDecodeResult;
    readFile?: (file: File) => Promise<PatchFileContent>;
    recovery?: boolean;
  } = {},
) {
  const host = new MemoryHost(options.initial, { normalize: options.normalize, samples: options.samples, generation: true });
  const store = new MemoryStore();
  const messages: string[] = [];
  const confirms: string[] = [];
  let storeChanges = 0;
  let cleared = 0;
  const controller = new PatchSessionController({
    host,
    store,
    notify: (message) => messages.push(message),
    confirm: (message) => {
      confirms.push(message);
      return options.confirm ? options.confirm(message) : true;
    },
    onStoreChanged: () => {
      storeChanges++;
    },
    readFile: options.readFile,
    recovery: options.recovery,
    share: {
      parse: async () => options.share ?? { status: 'none' },
      clear: () => {
        cleared++;
      },
    },
  });
  controller.begin();
  return {
    host,
    store,
    controller,
    session: controller.session,
    messages,
    confirms,
    storeChanges: () => storeChanges,
    sharesCleared: () => cleared,
  };
}

// === Opening a patch fits it to the view (#185) ============================================================
{
  const t = setup({ share: { status: 'ok', json: statePatch({ shared: 1 }) } as ShareDecodeResult });
  assert.equal(t.host.fits, 0, 'the opening patch is left alone');
  await t.controller.loadDemo('Demo', statePatch({ demo: 1 }));
  assert.equal(t.host.fits, 1, 'a demo is fitted');
  assert.equal(t.session.dirty, false, 'fitting comes before the clean copy');
  await t.controller.loadShared('#patch=x');
  assert.equal(t.host.fits, 2, 'so is a shared patch');
  t.controller.loadBundled('/resource/x.bsk', 'x');
  assert.equal(t.host.fits, 3, 'and a bundled one');
  const stored = await t.store.save('Kept', statePatch({ kept: 1 }));
  await t.controller.loadStored(stored.id);
  assert.equal(t.host.fits, 4, 'and a saved one');
  await t.controller.newPatch();
  t.controller.adoptLoaded({ origin: 'api' });
  assert.equal(t.host.fits, 4, 'a new patch and the console API keep the view');
}

// === PatchSession on its own ===============================================================================
{
  const session = new PatchSession();
  assert.deepEqual(session.state(), { id: null, name: DEFAULT_PATCH_NAME, origin: 'new', dirty: false, unsaved: false });
  assert.equal(session.dirty, false, 'nothing observed yet: not dirty');

  session.reset({ origin: 'demo', name: '  Drum bus ', json: 'A' });
  assert.deepEqual(session.state(), { id: null, name: 'Drum bus', origin: 'demo', dirty: false, unsaved: false });
  assert.equal(session.observe('A').dirty, false);
  assert.equal(session.observe('B').dirty, true);
  assert.equal(session.observe('B').unsaved, true);
  assert.equal(session.observe('A').dirty, false, 'edit and revert is clean again');

  // Downloading makes it safe to leave but does not make it "saved" for auto-save.
  session.observe('B');
  session.markExported('B');
  assert.deepEqual([session.dirty, session.unsaved], [true, false]);
  session.observe('C');
  assert.deepEqual([session.dirty, session.unsaved], [true, true], 'a later edit is unsaved again');

  session.markSaved({ id: 'x', name: 'Saved', json: 'C' });
  assert.deepEqual(session.state(), { id: 'x', name: 'Saved', origin: 'demo', dirty: false, unsaved: false });

  // Deleting the stored copy leaves the work with no clean copy anywhere.
  session.detach();
  assert.deepEqual([session.id, session.dirty, session.unsaved], [null, true, true]);

  // A new load resets everything, including an old export.
  session.markExported('C');
  session.reset({ origin: 'file', name: '', json: 'D' });
  assert.deepEqual(session.state(), { id: null, name: DEFAULT_PATCH_NAME, origin: 'file', dirty: false, unsaved: false });
  session.observe('D2');
  assert.equal(session.unsaved, true);

  // Restoring a dirty snapshot stays dirty even if the content matches nothing known.
  session.restore({ id: 'p', name: 'Resumed', origin: 'recovery', json: 'E', dirty: true });
  assert.deepEqual(session.state(), { id: 'p', name: 'Resumed', origin: 'recovery', dirty: true, unsaved: true });
  session.restore({ id: 'p', name: 'Resumed', origin: 'recovery', json: 'E', dirty: false });
  assert.equal(session.dirty, false);

  // Listeners hear changes once, not on every observe.
  const seen: string[] = [];
  const stop = session.subscribe((s) => seen.push(`${s.name}:${s.dirty}`));
  session.observe('E');
  session.observe('E');
  session.observe('F');
  session.observe('F');
  assert.deepEqual(seen, ['Resumed:false', 'Resumed:true']);
  stop();
  session.observe('G');
  assert.equal(seen.length, 2, 'unsubscribed');
}

// === Every load path resets the session ====================================================================
{
  // Browser list: the session becomes that stored patch, so Save writes back to it.
  const t = setup();
  const saved = await t.store.save('Mine', statePatch({ bpm: 90 }));
  assert.equal(await t.controller.loadStored(saved.id), true);
  assert.deepEqual(t.session.state(), { id: saved.id, name: 'Mine', origin: 'browser', dirty: false, unsaved: false });
  assert.match(t.messages.at(-1) ?? '', /^Loaded "Mine"/);

  // Demo: no stored copy - the id is cleared, not left pointing at "Mine".
  assert.equal(await t.controller.loadDemo('Drum bus', statePatch({ demo: 1 })), true);
  assert.deepEqual(t.session.state(), { id: null, name: 'Drum bus', origin: 'demo', dirty: false, unsaved: false });
  assert.match(t.messages.at(-1) ?? '', /Loaded demo "Drum bus"/);

  // File (JSON).
  const file = { name: 'song.bsk', size: 10 } as unknown as File;
  const t2 = setup({ readFile: async () => ({ kind: 'json', json: statePatch({ file: 1 }) }) });
  await t2.store.save('Other', statePatch());
  t2.session.markSaved({ id: 'id-1', name: 'Other', json: t2.host.getJson() });
  assert.equal(await t2.controller.loadFile(file), true);
  assert.deepEqual([t2.session.id, t2.session.name, t2.session.origin], [null, 'song', 'file']);

  // File (desktop savestate).
  const t3 = setup({ readFile: async () => ({ kind: 'desktop', bytes: new Uint8Array(8) }) });
  assert.equal(await t3.controller.loadFile({ name: 'Old Song.bsk' } as unknown as File), true);
  assert.deepEqual([t3.session.id, t3.session.name, t3.session.origin], [null, 'Old Song', 'desktop']);
  assert.equal(t3.host.desktopImports, 1);

  // Share link.
  const t4 = setup({ share: { status: 'ok', json: statePatch({ shared: true }) } });
  t4.session.markSaved({ id: 'old', name: 'Old', json: t4.host.getJson() });
  assert.equal(await t4.controller.loadShared('#p=x'), true);
  assert.deepEqual([t4.session.id, t4.session.name, t4.session.origin], [null, 'Shared patch', 'share']);
  assert.equal(t4.session.dirty, false);

  // Bundled layout.
  const t5 = setup();
  t5.session.markSaved({ id: 'old', name: 'Old', json: t5.host.getJson() });
  assert.equal(t5.controller.loadBundled('savestate/wasm-starter.bsk', 'starter'), true);
  assert.deepEqual([t5.session.id, t5.session.name, t5.session.origin], [null, 'starter', 'bundled']);

  // Console API load (already done synchronously by the caller).
  t5.host.json = statePatch({ viaApi: 1 });
  t5.controller.adoptLoaded({ origin: 'api' });
  assert.deepEqual([t5.session.id, t5.session.origin, t5.session.dirty], [null, 'api', false]);

  // New patch returns to the page's opening state.
  const t6 = setup({ initial: statePatch({ opening: true }) });
  t6.host.edit({ changed: 1 });
  assert.equal(await t6.controller.newPatch(), true);
  assert.equal(JSON.parse(t6.host.getJson()).opening, true);
  assert.deepEqual([t6.session.origin, t6.session.dirty], ['new', false]);
}

// === The baseline is the module's own serialization, so clamping does not make a load "dirty" ===========
{
  const t = setup({ normalize: (json) => json.replace('"cutoff":99999', '"cutoff":20000') });
  assert.equal(await t.controller.loadDemo('Loud', statePatch({ cutoff: 99999 })), true);
  assert.equal(t.controller.refreshState().dirty, false, 'normalized on load, so identical to the baseline');
  t.host.edit({ cutoff: 100 });
  assert.equal(t.controller.refreshState().dirty, true);
}

// === The auto-save bug: loading something else never makes auto-save overwrite the previous patch ======
{
  const t = setup();
  const a = await t.store.save('Song A', statePatch({ song: 'A' }));
  await t.controller.loadStored(a.id);
  t.controller.setAutoSave(true);
  t.host.edit({ song: 'A edited' });
  await t.controller.tick();
  assert.equal(t.store.patches.get(a.id)?.name, 'Song A', 'auto-save keeps the patch name');
  assert.equal(JSON.parse(t.store.patches.get(a.id)!.json).song, 'A edited', 'and writes edits back to the same patch');
  assert.equal(t.session.dirty, false);
  assert.equal(t.store.patches.size, 1);

  // Now a demo is loaded and edited: auto-save must make a NEW patch, leaving Song A alone.
  await t.controller.loadDemo('Drum bus', statePatch({ song: 'demo' }));
  await t.controller.tick();
  assert.equal(t.store.patches.size, 1, 'loading a demo alone does not auto-save anything');
  t.host.edit({ song: 'demo edited' });
  await t.controller.tick();
  assert.equal(t.store.patches.size, 2);
  assert.equal(JSON.parse(t.store.patches.get(a.id)!.json).song, 'A edited', 'Song A is untouched by the demo session');
  const created = [...t.store.patches.values()].find((p) => p.id !== a.id)!;
  assert.equal(created.name, 'Drum bus', 'named after the demo, not "Auto-saved patch"');
  assert.equal(t.session.id, created.id, 'the session now belongs to the new patch');

  // Further edits go to that new patch, not to a third.
  t.host.edit({ song: 'demo edited more' });
  await t.controller.tick();
  assert.equal(t.store.patches.size, 2);

  // An untitled new patch auto-saves under the default auto-save name.
  const fresh = setup();
  fresh.controller.setAutoSave(true);
  await fresh.controller.tick();
  assert.equal(fresh.store.patches.size, 0, 'a clean session saves nothing');
  fresh.host.edit({ n: 1 });
  await fresh.controller.tick();
  assert.deepEqual([...fresh.store.patches.values()].map((p) => p.name), ['Auto-saved patch']);

  // Auto-save off: edits are not written.
  const off = setup();
  off.host.edit({ n: 1 });
  await off.controller.tick();
  assert.equal(off.store.patches.size, 0);
}

// === Deleting the open patch detaches the session ===========================================================
{
  const t = setup();
  const a = await t.store.save('Song A', statePatch({ song: 'A' }));
  await t.controller.loadStored(a.id);
  t.controller.setAutoSave(true);
  assert.equal(await t.controller.remove(a.id, 'Song A'), true);
  assert.equal(t.session.id, null);
  assert.equal(t.session.dirty, true, 'the work no longer has a stored copy');
  await t.controller.tick();
  assert.equal(t.store.patches.has(a.id), false, 'auto-save does not resurrect the deleted patch under its old id');
  assert.equal(t.store.patches.size, 1, 'it saves the work as a new patch instead');

  // Deleting some other patch leaves the session alone.
  const t2 = setup();
  const keep = await t2.store.save('Keep', statePatch());
  const other = await t2.store.save('Other', statePatch());
  await t2.controller.loadStored(keep.id);
  await t2.controller.remove(other.id, 'Other');
  assert.equal(t2.session.id, keep.id);
  assert.equal(t2.session.dirty, false);
}

// === Save, Save as, rename ====================================================================================
{
  const t = setup();
  t.host.edit({ n: 1 });
  const first = await t.controller.save('My patch');
  assert.ok(first);
  assert.equal(t.session.id, first!.id);
  assert.equal(t.session.dirty, false);
  assert.equal(t.storeChanges(), 1);

  t.host.edit({ n: 2 });
  const second = await t.controller.save();
  assert.equal(second!.id, first!.id, 'Save overwrites the session\'s own patch');
  assert.equal(second!.name, 'My patch', 'and keeps its name');

  const copy = await t.controller.saveAs('My patch copy');
  assert.notEqual(copy!.id, first!.id, 'Save as makes a new patch');
  assert.equal(t.session.id, copy!.id, 'and the session continues as the copy');
  assert.equal(JSON.parse(t.store.patches.get(first!.id)!.json).n, 2, 'the original is unchanged');
  t.host.edit({ n: 3 });
  await t.controller.save();
  assert.equal(JSON.parse(t.store.patches.get(first!.id)!.json).n, 2, 'later saves go to the copy only');
  assert.equal(JSON.parse(t.store.patches.get(copy!.id)!.json).n, 3);

  // A blank name falls back to the default.
  assert.equal((await t.controller.saveAs('   '))!.name, DEFAULT_PATCH_NAME);

  // Rename renames the open patch's session too.
  assert.equal(await t.controller.rename(copy!.id, 'Renamed'), true);
  assert.equal(t.store.patches.get(copy!.id)!.name, 'Renamed');
  assert.equal(await t.controller.rename('missing', 'x'), false);
}

// === A failing store is reported, and the work stays dirty ==========================================================
{
  const t = setup();
  t.host.edit({ n: 1 });
  t.store.failSaves = true;
  assert.equal(await t.controller.save('Nope'), null);
  assert.match(t.messages.at(-1) ?? '', /^Save failed: Browser storage is full/);
  assert.equal(t.session.id, null, 'a failed save does not claim an id');
  assert.equal(t.session.dirty, true, 'and the work is still unsaved');
  assert.ok(!t.messages.some((m) => /^Saved/.test(m)), 'never says "Saved"');

  // Auto-save reports a broken store once, not every tick.
  t.controller.setAutoSave(true);
  const before = t.messages.length;
  await t.controller.tick();
  await t.controller.tick();
  await t.controller.tick();
  assert.equal(t.messages.filter((m) => /^Auto-save failed/.test(m)).length, 1);
  assert.ok(t.messages.length - before <= 2);
  t.store.failSaves = false;
  await t.controller.tick();
  assert.equal(t.session.dirty, false, 'and recovers when the store does');
  assert.ok(t.messages.some((m) => /^Auto-saved/.test(m)));
}

// === Replacing unsaved work asks first ==================================================================================
{
  let answer = false;
  const t = setup({ confirm: () => answer });
  const saved = await t.store.save('Other', statePatch({ other: 1 }));
  assert.equal(await t.controller.loadStored(saved.id), true, 'nothing unsaved: no question');
  assert.equal(t.confirms.length, 0);

  t.host.edit({ typed: 'work' });
  assert.equal(await t.controller.loadDemo('Demo', statePatch({ demo: 1 })), false, 'declined: the load did not happen');
  assert.equal(JSON.parse(t.host.getJson()).typed, 'work');
  assert.equal(t.session.id, saved.id, 'and the session did not change');
  assert.match(t.confirms[0], /unsaved changes to "Other"/);
  assert.equal(t.host.loads.length, 1, 'the module was never asked to load');

  answer = true;
  assert.equal(await t.controller.loadDemo('Demo', statePatch({ demo: 1 })), true);
  assert.equal(t.session.origin, 'demo');

  // A download counts as keeping the work.
  answer = false;
  t.host.edit({ typed: 'more work' });
  t.controller.noteExported();
  assert.equal(await t.controller.loadStored(saved.id), true, 'exported work may be replaced without asking');
}

// === Loading validation and failure =======================================================================================
{
  const t = setup();
  const outcome = await t.controller.loadJson('not json', { origin: 'api' });
  assert.equal(outcome.ok, false);
  assert.equal(t.host.loads.length, 0, 'invalid JSON never reaches the module');
  assert.equal(t.session.origin, 'new', 'and the session is unchanged');

  t.host.acceptLoads = false;
  assert.equal(await t.controller.loadDemo('Broken', statePatch()), false);
  assert.match(t.messages.at(-1) ?? '', /failed to load/);
  assert.equal(t.session.origin, 'new', 'a refused load leaves the session as it was');

  const t2 = setup({ readFile: async () => Promise.reject(new Error('Patch exceeds the 5 MB limit')) });
  assert.equal(await t2.controller.loadFile({ name: 'big.bsk' } as unknown as File), false);
  assert.match(t2.messages.at(-1) ?? '', /big\.bsk: Patch exceeds the 5 MB limit/);
}

// === Samples: restored before the load, missing ones reported ======================================================================
{
  const t = setup({ samples: [SAMPLE_A] });
  const json = statePatch({ modules: [{ id: 1, extras: { sampleHash: SAMPLE_A } }, { id: 2, extras: { sampleHash: SAMPLE_B } }] });
  assert.equal(await t.controller.loadDemo('Two samples', json), true);
  assert.deepEqual(t.host.restoreRequests, [[SAMPLE_A, SAMPLE_B]]);
  assert.match(t.messages.at(-1) ?? '', /1 sample is not on this device/);

  // Storage unusable: everything is missing, the patch still loads.
  const broken = setup();
  broken.host.throwOnRestore = true;
  assert.equal(await broken.controller.loadDemo('S', withSample(SAMPLE_A)), true);
  assert.match(broken.messages.at(-1) ?? '', /1 sample is not on this device/);

  // No samples named: the store is not touched.
  const none = setup();
  await none.controller.loadDemo('Plain', statePatch());
  assert.deepEqual(none.host.restoreRequests, []);
}

// === Share links =====================================================================================================================
{
  // A good link loads, is cleared from the address bar, and reports missing samples.
  const t = setup({ share: { status: 'ok', json: withSample(SAMPLE_A) }, samples: [] });
  assert.equal(await t.controller.loadShared('#p=...'), true);
  assert.equal(t.sharesCleared(), 1, 'the fragment is removed once loaded');
  assert.match(t.messages.at(-1) ?? '', /^Loaded shared patch - 1 sample is not on this device/);

  // A bad link is reported and also cleared, so a reload does not repeat the error.
  const bad = setup({ share: { status: 'invalid', reason: 'the link is too long' } });
  assert.equal(await bad.controller.loadShared('#p=...'), true);
  assert.equal(bad.sharesCleared(), 1);
  assert.match(bad.messages.at(-1) ?? '', /Share link could not be loaded: the link is too long/);
  assert.equal(bad.host.loads.length, 0);

  // No link: nothing happens.
  const none = setup({ share: { status: 'none' } });
  assert.equal(await none.controller.loadShared(''), false);
  assert.equal(none.sharesCleared(), 0);
  assert.deepEqual(none.messages, []);
}

// === Two loads racing: the newer one wins ================================================================================================
{
  const t = setup({ samples: [SAMPLE_A] });
  let open!: () => void;
  t.host.gate = new Promise<void>((resolve) => {
    open = resolve;
  });
  const slow = t.controller.loadJson(withSample(SAMPLE_A, { which: 'slow' }), { origin: 'file', name: 'slow' });
  const fastGate = t.host.gate;
  t.host.gate = null;
  const fast = await t.controller.loadJson(statePatch({ which: 'fast' }), { origin: 'file', name: 'fast' });
  assert.equal(fast.ok, true);
  open();
  void fastGate;
  const late = await slow;
  assert.equal(late.ok, false, 'the older load noticed it was superseded');
  assert.equal(JSON.parse(t.host.getJson()).which, 'fast', 'and did not overwrite the newer patch');
  assert.equal(t.session.name, 'fast');
}

// === Recovery snapshot =====================================================================================================================
{
  // Two "page loads" share one store, as two loads of the page share one IndexedDB.
  const sharedStore = new MemoryStore();
  const mk = (initial?: string) => {
    const host = new MemoryHost(initial);
    const messages: string[] = [];
    const controller = new PatchSessionController({ host, store: sharedStore, notify: (m) => messages.push(m), share: { parse: async () => ({ status: 'none' }), clear: () => undefined } });
    controller.begin();
    return { host, controller, messages, session: controller.session };
  };
  const first = mk();
  first.host.edit({ typed: 'important work' });
  await first.controller.tick();
  assert.equal(sharedStore.recoveryWrites, 1);
  assert.equal(recovered(sharedStore)?.dirty, true);
  assert.equal(recovered(sharedStore)?.patchId, null);

  await first.controller.tick();
  assert.equal(sharedStore.recoveryWrites, 1, 'an unchanged patch is not rewritten every tick');

  const second = mk(); // the page after a reload: back at the opening patch
  assert.equal(await second.controller.restoreRecovery(), true);
  assert.equal(JSON.parse(second.host.getJson()).typed, 'important work', 'the edit came back');
  assert.equal(second.session.dirty, true, 'still unsaved: the page will warn before it is left');
  assert.equal(second.session.origin, 'recovery');
  assert.match(second.messages.at(-1) ?? '', /^Restored your unsaved work/);
  const writes = sharedStore.recoveryWrites;
  await second.controller.tick();
  assert.equal(sharedStore.recoveryWrites, writes, 'restoring does not immediately rewrite the same snapshot');

  // Nothing to restore when the snapshot is the opening patch, or a clean unsaved-nowhere session.
  const third = mk(first.host.getJson());
  assert.equal(await third.controller.restoreRecovery(), false);

  // A clean snapshot of a patch that was never saved is not worth restoring (the demo/file/URL is the copy).
  sharedStore.recovery = { json: statePatch({ clean: 1 }), patchId: null, name: 'Demo', origin: 'demo', dirty: false, savedAt: 1 };
  assert.equal(await mk().controller.restoreRecovery(), false);

  // A clean snapshot of a SAVED patch reopens it, still attached to its id.
  const saved = await sharedStore.save('Saved song', statePatch({ clean: 2 }));
  sharedStore.recovery = { json: saved.json, patchId: saved.id, name: 'Saved song', origin: 'browser', dirty: false, savedAt: 1 };
  const fourth = mk();
  assert.equal(await fourth.controller.restoreRecovery(), true);
  assert.deepEqual([fourth.session.id, fourth.session.name, fourth.session.dirty], [saved.id, 'Saved song', false]);
  assert.match(fourth.messages.at(-1) ?? '', /^Reopened "Saved song"/);

  // A dirty snapshot whose saved patch has been deleted detaches (a later save must not resurrect that id).
  sharedStore.recovery = { json: statePatch({ orphan: 1 }), patchId: 'gone', name: 'Gone', origin: 'browser', dirty: true, savedAt: 1 };
  const fifth = mk();
  assert.equal(await fifth.controller.restoreRecovery(), true);
  assert.deepEqual([fifth.session.id, fifth.session.dirty, fifth.session.name], [null, true, 'Gone']);

  // Saving the restored work makes it clean, and the next snapshot says so.
  await fifth.controller.save();
  await fifth.controller.tick();
  assert.equal(recovered(sharedStore)?.dirty, false);
  assert.equal(recovered(sharedStore)?.patchId, fifth.session.id);

  // Samples in a snapshot are restored through the same path as any load.
  const hostWithSamples = new MemoryHost(undefined, { samples: [SAMPLE_A] });
  const c = new PatchSessionController({ host: hostWithSamples, store: sharedStore, notify: () => undefined });
  c.begin();
  sharedStore.recovery = { json: withSample(SAMPLE_A, { x: 1 }), patchId: null, name: 'With sample', origin: 'file', dirty: true, savedAt: 1 };
  assert.equal(await c.restoreRecovery(), true);
  assert.deepEqual(hostWithSamples.restoreRequests, [[SAMPLE_A]]);

  // A corrupt snapshot (the module refuses it) is skipped quietly; the page opens normally.
  const refusing = new MemoryHost();
  const rc = new PatchSessionController({ host: refusing, store: sharedStore, notify: () => undefined });
  rc.begin();
  refusing.acceptLoads = false;
  sharedStore.recovery = { json: statePatch({ bad: 1 }), patchId: null, name: 'Bad', origin: 'new', dirty: true, savedAt: 1 };
  assert.equal(await rc.restoreRecovery(), false);
  assert.equal(rc.session.origin, 'new');

  // Recovery off: nothing written, nothing restored.
  const disabled = setup({ recovery: false });
  disabled.host.edit({ n: 1 });
  await disabled.controller.tick();
  assert.equal(disabled.store.recoveryWrites, 0);
  disabled.store.recovery = { json: statePatch({ z: 1 }), patchId: null, name: 'x', origin: 'new', dirty: true, savedAt: 1 };
  assert.equal(await disabled.controller.restoreRecovery(), false);
}

// === Recovery failures are surfaced once, and writes resume ==================================================================================
{
  const t = setup();
  t.store.failRecovery = true;
  t.host.edit({ n: 1 });
  await t.controller.tick();
  await t.controller.tick();
  assert.equal(t.messages.filter((m) => /not being backed up/.test(m)).length, 1, 'warned once');
  t.store.failRecovery = false;
  await t.controller.tick();
  assert.equal(t.store.recovery?.dirty, true, 'the next tick retries and succeeds');
  assert.ok(t.controller.getRecoverySavedAt() !== null);

  // flush() is what pagehide / visibilitychange call: it writes immediately.
  t.host.edit({ n: 2 });
  await t.controller.flush();
  assert.equal(JSON.parse(t.store.recovery!.json).n, 2);

  await t.controller.discardRecovery();
  assert.equal(t.store.recovery, null);
}

// === Leaving the page ===========================================================================================================================
{
  const t = setup();
  assert.equal(t.controller.shouldBlockUnload(), false, 'nothing to lose');
  t.host.edit({ n: 1 });
  assert.equal(t.controller.shouldBlockUnload(), true, 'unsaved edits: block');
  await t.controller.save('Kept');
  assert.equal(t.controller.shouldBlockUnload(), false, 'saved: no prompt');
  t.host.edit({ n: 2 });
  assert.equal(t.controller.shouldBlockUnload(), true);
  t.controller.noteExported();
  assert.equal(t.controller.shouldBlockUnload(), false, 'downloaded: no prompt');

  // A deliberate reload (backend switch) asks once and then does not double-prompt.
  let answer = false;
  const s = setup({ confirm: () => answer });
  assert.equal(s.controller.confirmLeave('Switching the renderer'), true, 'nothing unsaved: go');
  assert.equal(s.confirms.length, 0);
  s.host.edit({ n: 1 });
  assert.equal(s.controller.confirmLeave('Switching the renderer'), false, 'declined: stay');
  assert.match(s.confirms[0], /Switching the renderer reloads the page and discards them/);
  assert.equal(s.controller.shouldBlockUnload(), true, 'a declined switch keeps the unload guard');
  answer = true;
  assert.equal(s.controller.confirmLeave('Switching the renderer'), true);
  assert.equal(s.controller.shouldBlockUnload(), false, 'approved once: the browser prompt is skipped for this navigation');
}

console.warn = warn;
console.error = error;
console.log('patchSession tests passed');
