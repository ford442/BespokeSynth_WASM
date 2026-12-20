import assert from 'node:assert/strict';
import { PatchSessionController } from '../../src/patch/patchSession.ts';
import { MemoryHost, MemoryStore, statePatch } from './support/memoryHost.ts';

const warn = console.warn;
const error = console.error;
console.warn = () => undefined;
console.error = () => undefined;

// The background tick must not serialize the patch while nothing changed (edit generation), but must
// still notice every edit, retry failed writes, and let the page-hide flush through.

function setup(options: { generation?: boolean; recovery?: boolean } = {}) {
  const host = new MemoryHost(statePatch({ bpm: 120 }), { generation: options.generation ?? true });
  const store = new MemoryStore();
  const messages: string[] = [];
  const controller = new PatchSessionController({
    host,
    store,
    notify: (message) => messages.push(message),
    recovery: options.recovery ?? true,
    share: { parse: async () => ({ status: 'none' }), clear: () => undefined },
  });
  controller.begin();
  return { host, store, controller, messages };
}

// === An idle patch is never serialized by the tick ==============================================
{
  const t = setup();
  t.host.edit({ bpm: 90 });
  await t.controller.tick();
  assert.equal(t.store.recoveryWrites, 1, 'the first edit is written');
  const calls = t.host.getJsonCalls;
  for (let i = 0; i < 20; i++) await t.controller.tick();
  assert.equal(t.host.getJsonCalls, calls, 'twenty idle ticks serialize nothing');
  assert.equal(t.store.recoveryWrites, 1, 'and write nothing');
}

// === A new edit wakes it exactly once ============================================================
{
  const t = setup();
  t.host.edit({ bpm: 90 });
  await t.controller.tick();
  t.host.edit({ bpm: 91 });
  const before = t.host.getJsonCalls;
  await t.controller.tick();
  assert.ok(t.host.getJsonCalls > before, 'the edit is serialized');
  assert.equal(t.store.recoveryWrites, 2);
  assert.equal(JSON.parse(t.store.recovery!.json).bpm, 91);
  const settled = t.host.getJsonCalls;
  await t.controller.tick();
  assert.equal(t.host.getJsonCalls, settled, 'and the tick after it is idle again');
}

// === Auto-save follows edits, and only edits ======================================================
{
  const t = setup();
  t.controller.setAutoSave(true);
  await t.controller.tick();
  assert.equal(t.store.patches.size, 0, 'a clean session saves nothing');
  t.host.edit({ n: 1 });
  await t.controller.tick();
  assert.equal(t.store.patches.size, 1, 'the edit is auto-saved');
  const saves = t.store.saveCalls.length;
  for (let i = 0; i < 5; i++) await t.controller.tick();
  assert.equal(t.store.saveCalls.length, saves, 'idle ticks save nothing more');
  t.host.edit({ n: 2 });
  await t.controller.tick();
  assert.equal(t.store.saveCalls.length, saves + 1, 'the next edit is saved');
}

// === A failed write is retried even though nothing was edited in between ==========================
{
  const t = setup();
  t.host.edit({ n: 1 });
  t.store.failRecovery = true;
  await t.controller.tick();
  assert.equal(t.store.recoveryWrites, 0, 'the write failed');
  t.store.failRecovery = false;
  await t.controller.tick();
  assert.equal(t.store.recoveryWrites, 1, 'the next tick retries without a new edit');
  await t.controller.tick();
  assert.equal(t.store.recoveryWrites, 1, 'and settles');

  const saving = setup();
  saving.controller.setAutoSave(true);
  saving.host.edit({ n: 1 });
  saving.store.failSaves = true;
  await saving.controller.tick();
  assert.equal(saving.store.patches.size, 0);
  saving.store.failSaves = false;
  await saving.controller.tick();
  assert.equal(saving.store.patches.size, 1, 'a failed auto-save is retried too');
}

// === Session changes with no edit still reach the recovery snapshot ===============================
{
  const t = setup();
  t.host.edit({ n: 1 });
  await t.controller.tick();
  assert.equal(t.store.recovery!.name, 'Untitled patch');
  const saved = await t.controller.saveAs('Song');
  assert.ok(saved, 'the work is saved under a name');
  await t.controller.tick();
  assert.equal(t.store.recovery!.name, 'Song', 'renaming the session updates the snapshot without an edit');
  assert.equal(t.store.recovery!.dirty, false);
}

// === Loading a patch counts as an edit =============================================================
{
  const t = setup();
  t.host.edit({ n: 1 });
  await t.controller.tick();
  const other = await t.store.save('Other', statePatch({ other: true }));
  await t.controller.loadStored(other.id);
  await t.controller.tick();
  assert.equal(JSON.parse(t.store.recovery!.json).other, true, 'the loaded patch reaches the snapshot');
  assert.equal(t.controller.refreshState().dirty, false);
}

// === The page-hide flush only writes what changed ================================================
{
  const t = setup();
  t.host.edit({ n: 1 });
  await t.controller.flush();
  assert.equal(t.store.recoveryWrites, 1, 'flush writes the edit');
  const calls = t.host.getJsonCalls;
  await t.controller.flush();
  await t.controller.flush();
  assert.equal(t.host.getJsonCalls, calls, 'a second flush with no edit serializes nothing');
  t.host.edit({ n: 2 });
  await t.controller.flush();
  assert.equal(t.store.recoveryWrites, 2, 'but an edit made since is flushed');
  assert.equal(JSON.parse(t.store.recovery!.json).n, 2);
}

// === Discarding the recovery snapshot lets the next tick write it again ===========================
{
  const t = setup();
  t.host.edit({ n: 1 });
  await t.controller.tick();
  await t.controller.discardRecovery();
  assert.equal(t.store.recovery, null);
  await t.controller.tick();
  assert.equal(JSON.parse(t.store.recovery!.json).n, 1, 'the unchanged patch is written again');
}

// === refreshState does not serialize an unchanged patch =========================================
{
  const t = setup();
  t.host.edit({ n: 1 });
  assert.equal(t.controller.refreshState().dirty, true);
  const calls = t.host.getJsonCalls;
  for (let i = 0; i < 10; i++) t.controller.refreshState();
  assert.equal(t.host.getJsonCalls, calls, 'repeated polls (unload check, console API) are free');
  assert.equal(t.controller.shouldBlockUnload(), true);
  assert.equal(t.host.getJsonCalls, calls, 'the unload check too');
  t.host.edit({ n: 2 });
  t.controller.refreshState();
  assert.ok(t.host.getJsonCalls > calls, 'an edit is seen');
}

// === A host without a generation keeps the old behaviour: every tick looks ========================
{
  const t = setup({ generation: false });
  t.host.edit({ n: 1 });
  await t.controller.tick();
  const calls = t.host.getJsonCalls;
  await t.controller.tick();
  assert.ok(t.host.getJsonCalls > calls, 'without a generation each tick still serializes');
  assert.equal(t.store.recoveryWrites, 1, 'but identical text is not rewritten');
}

// === Recovery off: the tick still tracks auto-save but writes no snapshot ===========================
{
  const t = setup({ recovery: false });
  t.controller.setAutoSave(true);
  t.host.edit({ n: 1 });
  await t.controller.tick();
  assert.equal(t.store.recoveryWrites, 0);
  assert.equal(t.store.patches.size, 1);
}

console.warn = warn;
console.error = error;
console.log('# patchIdleTick.test.ts passed');
