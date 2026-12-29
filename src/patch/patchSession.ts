/**
 * The patch the user is working on, and everything that can change or lose it.
 *
 * `PatchSession` is one small state object (which browser-stored patch the work belongs to, its
 * name, whether it differs from what was last loaded or saved). Every load path - browser list,
 * file, demo, share link, bundled layout, desktop import, recovery, the console API - ends in the
 * same reset, so a save or auto-save can never write to a patch the work did not come from.
 *
 * `PatchSessionController` owns the operations around it: save / save as / rename / delete,
 * auto-save, the always-on recovery snapshot, share-link and sample handling, and the "is there
 * unsaved work" question the page asks before it unloads. It talks to the WASM module only through
 * `PatchHost` and to IndexedDB only through `PatchStore`, so tests run it on plain objects.
 */

import {
  PATCH_DEFAULT_AUTOSAVE_NAME,
  describeStorageError,
  requestPersistentStorage,
  validatePatchJson,
  type PatchStore,
  type StoredPatch,
} from '../patchStorage';
import { collectSampleHashes } from '../samples/opfsStore';
import { clearShareFragment, parsePatchFragment, type ShareDecodeResult } from '../samples/patchShare';

export const DEFAULT_PATCH_NAME = 'Untitled patch';

/** Where the current patch came from. */
export type PatchOrigin =
  | 'new'
  | 'browser'
  | 'file'
  | 'desktop'
  | 'demo'
  | 'share'
  | 'bundled'
  | 'recovery'
  | 'api';

export interface PatchSessionState {
  /** The browser-stored patch a save writes to; null until the work has been saved once. */
  id: string | null;
  name: string;
  origin: PatchOrigin;
  /** Differs from what was last loaded or saved to the browser store (auto-save looks at this). */
  dirty: boolean;
  /** Dirty and not downloaded since: what the page warns about before it unloads. */
  unsaved: boolean;
}

export class PatchSession {
  private idValue: string | null = null;
  private nameValue = DEFAULT_PATCH_NAME;
  private originValue: PatchOrigin = 'new';
  /** JSON the work is compared with; null means "no clean copy exists", so any content is dirty. */
  private baseline: string | null = null;
  private exported: string | null = null;
  private current: string | null = null;
  private readonly listeners = new Set<(state: PatchSessionState) => void>();
  private lastEmitted = '';

  get id(): string | null {
    return this.idValue;
  }

  get name(): string {
    return this.nameValue;
  }

  get origin(): PatchOrigin {
    return this.originValue;
  }

  get dirty(): boolean {
    return this.current !== null && (this.baseline === null || this.current !== this.baseline);
  }

  get unsaved(): boolean {
    return this.dirty && this.current !== this.exported;
  }

  state(): PatchSessionState {
    return {
      id: this.idValue,
      name: this.nameValue,
      origin: this.originValue,
      dirty: this.dirty,
      unsaved: this.unsaved,
    };
  }

  /**
   * A patch was just loaded: the session becomes that patch, clean. `json` must be the module's own
   * serialization after the load (it normalizes values), not the text that was loaded.
   */
  reset(info: { origin: PatchOrigin; name?: string; id?: string | null; json: string }): void {
    this.originValue = info.origin;
    this.idValue = info.id ?? null;
    this.nameValue = info.name?.trim() || DEFAULT_PATCH_NAME;
    this.baseline = info.json;
    this.exported = null;
    this.current = info.json;
    this.emit();
  }

  /** The work was written to the browser store as `patch`; the session now belongs to it. */
  markSaved(patch: { id: string; name: string; json: string }): void {
    this.idValue = patch.id;
    this.nameValue = patch.name.trim() || DEFAULT_PATCH_NAME;
    this.baseline = patch.json;
    this.exported = null;
    this.current = patch.json;
    this.emit();
  }

  /** The work was downloaded as a file: it is safe to leave, but not "saved" for auto-save. */
  markExported(json: string): void {
    this.exported = json;
    this.emit();
  }

  /** The stored copy was deleted: the work is no longer saved anywhere. */
  detach(): void {
    this.idValue = null;
    this.baseline = null;
    this.emit();
  }

  rename(name: string): void {
    this.nameValue = name.trim() || DEFAULT_PATCH_NAME;
    this.emit();
  }

  /**
   * Resumes a session from a recovery snapshot. A dirty one has no known clean copy to compare
   * with, so it stays dirty until saved: a stray prompt costs less than lost work.
   */
  restore(info: {
    id: string | null;
    name: string;
    origin: PatchOrigin;
    json: string;
    dirty: boolean;
  }): void {
    this.idValue = info.id;
    this.nameValue = info.name.trim() || DEFAULT_PATCH_NAME;
    this.originValue = info.origin;
    this.baseline = info.dirty ? null : info.json;
    this.exported = null;
    this.current = info.json;
    this.emit();
  }

  /** Records the module's current serialization and reports the resulting state. */
  observe(json: string): PatchSessionState {
    this.current = json;
    this.emit();
    return this.state();
  }

  subscribe(listener: (state: PatchSessionState) => void): () => void {
    this.listeners.add(listener);
    listener(this.state());
    return () => this.listeners.delete(listener);
  }

  private emit(): void {
    const state = this.state();
    const key = JSON.stringify(state);
    if (key === this.lastEmitted) return;
    this.lastEmitted = key;
    for (const listener of this.listeners) listener(state);
  }
}

/** The WASM module, as the session needs it. */
export interface PatchHost {
  getJson(): string;
  /**
   * A number that advances on every change the patch JSON could show (`bespoke_get_edit_generation`);
   * equal values mean `getJson()` would return the same text. Hosts without one omit it, and every
   * tick serializes. Null while there is no module.
   */
  editGeneration?(): number | null;
  loadJson(json: string): boolean;
  loadBundled(path: string): boolean;
  importDesktop(bytes: Uint8Array): boolean;
  /** Zooms and pans so that the whole patch is on screen; called when one is opened. */
  fitView?(): void;
  /** Loads the samples the patch names from the Origin Private File System; reports what is missing. */
  restoreSamples(hashes: string[]): Promise<{ restored: string[]; missing: string[] }>;
  /** " - 2 unsupported modules kept as placeholders", or "". */
  placeholderNotice(): string;
}

export type PatchFileContent = { kind: 'json'; json: string } | { kind: 'desktop'; bytes: Uint8Array };

export interface PatchSessionControllerOptions {
  host: PatchHost;
  store: PatchStore;
  /** A user-visible status line (toast). */
  notify: (message: string, durationMs?: number) => void;
  /** Reads a picked file; throws with a readable message when it is too large or not a patch. */
  readFile?: (file: File) => Promise<PatchFileContent>;
  /** Asks before work is replaced or left. Defaults to "yes" (tests, headless). */
  confirm?: (message: string) => boolean;
  /** The saved-patch list changed (a save, rename or delete). */
  onStoreChanged?: () => void;
  /** Write the always-on recovery snapshot. */
  recovery?: boolean;
  share?: {
    parse?: (hash: string) => Promise<ShareDecodeResult>;
    clear?: () => void;
  };
  session?: PatchSession;
}

export interface LoadInfo {
  origin: PatchOrigin;
  name?: string;
  /** Set when the patch is a browser-stored one, so a save goes back to it. */
  id?: string | null;
}

export type LoadOutcome =
  | { ok: true; notice: string; missing: string[] }
  | { ok: false; error: string; missing: string[] };

function baseName(fileName: string): string {
  return fileName.replace(/\.[^.]+$/, '') || fileName;
}

/** " - 2 samples are not on this device (import again to hear them)", or "". */
export function missingSamplesNotice(missing: readonly string[]): string {
  if (missing.length === 0) return '';
  const many = missing.length !== 1;
  return ` - ${missing.length} ${many ? 'samples are' : 'sample is'} not on this device (import again to hear ${many ? 'them' : 'it'})`;
}

export class PatchSessionController {
  readonly session: PatchSession;
  private readonly host: PatchHost;
  private readonly store: PatchStore;
  private readonly notify: PatchSessionControllerOptions['notify'];
  private readonly readFile: NonNullable<PatchSessionControllerOptions['readFile']>;
  private readonly confirmFn: NonNullable<PatchSessionControllerOptions['confirm']>;
  private readonly onStoreChanged: () => void;
  private readonly recoveryEnabled: boolean;
  private readonly parseShare: (hash: string) => Promise<ShareDecodeResult>;
  private readonly clearShare: () => void;

  private defaultJson = '{}';
  private autoSave = false;
  private ticking = false;
  private backgroundPaused = false;
  /** The edit generation `session.current` was last observed at (null: never, or no generation). */
  private observedGeneration: number | null = null;
  /** The generation and session state a background tick last finished with: the next one skips if unchanged. */
  private settledGeneration: number | null = null;
  private settledSessionKey = '';
  /** Same for the recovery snapshot, which `flush()` (page hide) also writes. */
  private recoveryGeneration: number | null = null;
  private recoverySessionKey = '';
  private loadSeq = 0;
  private lastRecoveryKey = '';
  private recoveryWarned = false;
  private autoSaveWarned = false;
  private recoverySavedAt: number | null = null;
  private leaveApproved = false;
  private leaveTimer: ReturnType<typeof setTimeout> | null = null;

  constructor(options: PatchSessionControllerOptions) {
    this.session = options.session ?? new PatchSession();
    this.host = options.host;
    this.store = options.store;
    this.notify = options.notify;
    this.readFile = options.readFile ?? (() => Promise.reject(new Error('File loading is not available')));
    this.confirmFn = options.confirm ?? (() => true);
    this.onStoreChanged = options.onStoreChanged ?? (() => undefined);
    this.recoveryEnabled = options.recovery ?? true;
    this.parseShare = options.share?.parse ?? parsePatchFragment;
    this.clearShare = options.share?.clear ?? clearShareFragment;
  }

  // ---- startup -------------------------------------------------------------------------------

  /** The module has finished initializing: its current patch is the clean "new patch" state. */
  begin(): void {
    this.defaultJson = this.host.getJson();
    this.session.reset({ origin: 'new', json: this.defaultJson });
    this.lastRecoveryKey = this.recoveryKey(this.defaultJson);
  }

  /**
   * Brings back the work of the last page (a reload, a crash, a closed tab) when it had unsaved
   * changes or belonged to a saved patch. Returns whether anything was restored. Call before
   * anything else loads a patch, and skip it when the URL names one.
   */
  async restoreRecovery(): Promise<boolean> {
    if (!this.recoveryEnabled) return false;
    let snapshot;
    try {
      snapshot = await this.store.loadRecovery();
    } catch (error) {
      console.warn('Recovery snapshot unreadable:', error);
      return false;
    }
    if (!snapshot) return false;
    if (!snapshot.dirty && !snapshot.patchId) return false;
    if (snapshot.json === this.host.getJson()) return false;

    let stored: StoredPatch | undefined;
    if (snapshot.patchId) {
      try {
        stored = await this.store.get(snapshot.patchId);
      } catch {
        stored = undefined;
      }
    }
    const seq = ++this.loadSeq;
    const outcome = await this.applyPatch(snapshot.json, seq);
    if (!outcome.ok) {
      console.warn('Recovery snapshot could not be loaded:', outcome.error);
      return false;
    }
    this.session.restore({
      id: stored ? snapshot.patchId : null,
      name: snapshot.name,
      origin: 'recovery',
      json: this.host.getJson(),
      // A snapshot whose saved patch is gone has no clean copy anywhere.
      dirty: snapshot.dirty || !stored,
    });
    this.lastRecoveryKey = this.recoveryKey(this.host.getJson());
    this.notify(
      snapshot.dirty
        ? `Restored your unsaved work${snapshot.name !== DEFAULT_PATCH_NAME ? ` on "${snapshot.name}"` : ''}${outcome.notice}${missingSamplesNotice(outcome.missing)}`
        : `Reopened "${snapshot.name}"${outcome.notice}${missingSamplesNotice(outcome.missing)}`,
      6000,
    );
    return true;
  }

  // ---- loading -------------------------------------------------------------------------------

  /** Validates, restores the patch's samples, then loads it; does not touch the session. */
  private async applyPatch(json: string, seq: number): Promise<LoadOutcome> {
    try {
      validatePatchJson(json);
    } catch (error) {
      return { ok: false, error: error instanceof Error ? error.message : String(error), missing: [] };
    }
    let missing: string[] = [];
    const hashes = collectSampleHashes(json);
    if (hashes.length > 0) {
      try {
        missing = (await this.host.restoreSamples(hashes)).missing;
      } catch (error) {
        console.warn('Samples could not be restored:', error);
        missing = hashes;
      }
    }
    // A newer load started while samples were being read: it wins.
    if (seq !== this.loadSeq) return { ok: false, error: 'superseded by a newer load', missing };
    if (!this.host.loadJson(json)) return { ok: false, error: 'The patch could not be loaded', missing };
    return { ok: true, notice: this.host.placeholderNotice(), missing };
  }

  /** Loads patch JSON and makes it the session. The one funnel for every JSON load path. */
  async loadJson(json: string, info: LoadInfo): Promise<LoadOutcome> {
    const seq = ++this.loadSeq;
    const outcome = await this.applyPatch(json, seq);
    if (outcome.ok) {
      // Before the session takes its clean copy: the view is part of the patch.
      if (info.origin !== 'new') this.host.fitView?.();
      this.session.reset({ origin: info.origin, name: info.name, id: info.id ?? null, json: this.host.getJson() });
    }
    return outcome;
  }

  /**
   * A load already happened outside the controller (the console API's synchronous `loadStateJson`,
   * a bundled layout): the session follows the module.
   */
  adoptLoaded(info: LoadInfo): void {
    this.loadSeq++;
    this.session.reset({ origin: info.origin, name: info.name, id: info.id ?? null, json: this.host.getJson() });
  }

  /** Whether replacing the current work is fine: yes when nothing is unsaved, else ask. */
  confirmReplace(what = 'load another patch'): boolean {
    if (!this.refreshState().unsaved) return true;
    return this.confirmFn(`You have unsaved changes to "${this.session.name}". Discard them and ${what}?`);
  }

  async loadStored(id: string): Promise<boolean> {
    const patch = await this.store.get(id);
    if (!patch) {
      this.notify('Select a saved patch to load');
      return false;
    }
    if (!this.confirmReplace(`load "${patch.name}"`)) return false;
    const outcome = await this.loadJson(patch.json, { origin: 'browser', name: patch.name, id: patch.id });
    this.notify(
      outcome.ok
        ? `Loaded "${patch.name}"${outcome.notice}${missingSamplesNotice(outcome.missing)}`
        : `Failed to load patch: ${outcome.error}`,
    );
    return outcome.ok;
  }

  async loadDemo(title: string, json: string): Promise<boolean> {
    if (!this.confirmReplace(`load the demo "${title}"`)) return false;
    const outcome = await this.loadJson(json, { origin: 'demo', name: title });
    this.notify(
      outcome.ok
        ? `Loaded demo "${title}" - Space plays${outcome.notice}${missingSamplesNotice(outcome.missing)}`
        : `Demo "${title}" failed to load`,
    );
    return outcome.ok;
  }

  async loadFile(file: File): Promise<boolean> {
    if (!this.confirmReplace(`load ${file.name}`)) return false;
    let content: PatchFileContent;
    try {
      content = await this.readFile(file);
    } catch (error) {
      this.notify(`Could not read ${file.name}: ${error instanceof Error ? error.message : String(error)}`, 6000);
      return false;
    }
    if (content.kind === 'desktop') {
      const seq = ++this.loadSeq;
      const ok = this.host.importDesktop(content.bytes);
      if (ok && seq === this.loadSeq) {
        this.host.fitView?.();
        this.session.reset({ origin: 'desktop', name: baseName(file.name), json: this.host.getJson() });
        this.notify(`Imported desktop patch ${file.name}${this.host.placeholderNotice()}`);
      } else if (!ok) {
        this.notify(`${file.name} could not be imported`);
      }
      return ok;
    }
    const outcome = await this.loadJson(content.json, { origin: 'file', name: baseName(file.name) });
    this.notify(
      outcome.ok
        ? `Loaded ${file.name}${outcome.notice}${missingSamplesNotice(outcome.missing)}`
        : `Could not load ${file.name}: ${outcome.error}`,
      outcome.ok ? undefined : 6000,
    );
    return outcome.ok;
  }

  /**
   * Loads the patch a share link carries, then removes it from the address bar so a reload brings
   * back the work, not the link. Returns whether the URL held a share link.
   */
  async loadShared(hash: string): Promise<boolean> {
    const decoded = await this.parseShare(hash);
    if (decoded.status === 'none') return false;
    this.clearShare();
    if (decoded.status === 'invalid') {
      this.notify(`Share link could not be loaded: ${decoded.reason}`, 8000);
      return true;
    }
    const outcome = await this.loadJson(decoded.json, { origin: 'share', name: 'Shared patch' });
    this.notify(
      outcome.ok
        ? `Loaded shared patch${outcome.notice}${missingSamplesNotice(outcome.missing)}`
        : `Share link could not be loaded: ${outcome.error}`,
      outcome.missing.length > 0 || !outcome.ok ? 8000 : undefined,
    );
    return true;
  }

  loadBundled(path: string, name: string): boolean {
    const ok = this.host.loadBundled(path);
    if (ok) this.host.fitView?.();
    if (ok) this.adoptLoaded({ origin: 'bundled', name });
    return ok;
  }

  /** Starts over with the patch the page opened with. */
  async newPatch(): Promise<boolean> {
    if (!this.confirmReplace('start a new patch')) return false;
    const outcome = await this.loadJson(this.defaultJson, { origin: 'new' });
    this.notify(outcome.ok ? 'New patch' : 'Could not start a new patch');
    return outcome.ok;
  }

  // ---- saving --------------------------------------------------------------------------------

  /** Saves to the browser store: back to the session's own patch when it has one, else a new one. */
  async save(name?: string): Promise<StoredPatch | null> {
    return this.write(name?.trim() || this.session.name, this.session.id ?? undefined, 'Saved');
  }

  /** Saves a copy under a new name; the session continues as that copy. */
  async saveAs(name: string): Promise<StoredPatch | null> {
    return this.write(name.trim() || DEFAULT_PATCH_NAME, undefined, 'Saved');
  }

  /** `quiet` is the auto-save path: no success toast here, and a failing store is reported once, not every tick. */
  private async write(name: string, id: string | undefined, verb: string, quiet = false): Promise<StoredPatch | null> {
    const json = this.host.getJson();
    this.session.observe(json);
    try {
      const patch = await this.store.save(name, json, id);
      this.session.markSaved({ id: patch.id, name: patch.name, json });
      this.onStoreChanged();
      if (quiet) {
        this.autoSaveWarned = false;
      } else {
        this.notify(`${verb} "${patch.name}"`);
        // Asked once, after the first save the user chose, so the browser's prompt has a reason.
        void requestPersistentStorage();
      }
      return patch;
    } catch (error) {
      console.error('Patch save failed:', error);
      if (!quiet || !this.autoSaveWarned) this.notify(`${quiet ? 'Auto-save' : 'Save'} failed: ${describeStorageError(error)}`, 6000);
      if (quiet) this.autoSaveWarned = true;
      return null;
    }
  }

  async rename(id: string, name: string): Promise<boolean> {
    const patch = await this.store.get(id);
    if (!patch) {
      this.notify('Select a saved patch to rename');
      return false;
    }
    try {
      const renamed = await this.store.save(name, patch.json, id);
      if (this.session.id === id) this.session.rename(renamed.name);
      this.onStoreChanged();
      this.notify(`Renamed to "${renamed.name}"`);
      return true;
    } catch (error) {
      this.notify(`Rename failed: ${describeStorageError(error)}`, 6000);
      return false;
    }
  }

  async remove(id: string, name: string): Promise<boolean> {
    try {
      await this.store.remove(id);
    } catch (error) {
      this.notify(`Delete failed: ${describeStorageError(error)}`, 6000);
      return false;
    }
    // The open work no longer has a stored copy: the next save must not resurrect or overwrite one.
    if (this.session.id === id) this.session.detach();
    this.onStoreChanged();
    this.notify(`Deleted "${name}"`);
    return true;
  }

  /** The user downloaded the patch as a file. */
  noteExported(): void {
    this.session.markExported(this.host.getJson());
  }

  // ---- auto-save, recovery, unload -----------------------------------------------------------

  setAutoSave(enabled: boolean): void {
    this.autoSave = enabled;
  }

  get autoSaveEnabled(): boolean {
    return this.autoSave;
  }

  /** The module's state as the session sees it now (also updates `dirty`). */
  refreshState(): PatchSessionState {
    const generation = this.currentGeneration();
    // Nothing edited since the last observation: the module would serialize the same text.
    if (generation !== null && generation === this.observedGeneration) return this.session.state();
    const state = this.session.observe(this.host.getJson());
    this.observedGeneration = generation;
    return state;
  }

  private currentGeneration(): number | null {
    return this.host.editGeneration?.() ?? null;
  }

  /** The parts of the session state that decide what a recovery snapshot or auto-save would write. */
  private sessionKey(): string {
    const state = this.session.state();
    return `${state.id ?? ''}\u0000${state.name}\u0000${state.origin}\u0000${state.dirty}\u0000${state.unsaved}`;
  }

  /**
   * One pass of the background timer: notices edits, auto-saves a dirty session to its own patch
   * (or to a new one when it has none), and refreshes the recovery snapshot.
   */
  async tick(): Promise<void> {
    if (this.ticking || this.backgroundPaused) return;
    // Idle: no edit since the last pass finished, and nothing about the session changed either. The
    // patch is not serialized at all, so a large patch costs nothing while it sits.
    const generation = this.currentGeneration();
    if (generation !== null && generation === this.settledGeneration && this.sessionKey() === this.settledSessionKey) {
      return;
    }
    this.ticking = true;
    try {
      const state = this.refreshState();
      let saved = true;
      if (this.autoSave && state.dirty) {
        const name = this.session.id || this.session.name !== DEFAULT_PATCH_NAME ? this.session.name : PATCH_DEFAULT_AUTOSAVE_NAME;
        const patch = await this.write(name, this.session.id ?? undefined, 'Auto-saved', true);
        if (patch) this.notify(`Auto-saved "${patch.name}"`);
        else saved = false;
      }
      const recovered = await this.writeRecovery();
      // A failed write leaves the tick unsettled, so it is retried on the next pass.
      if (saved && recovered) {
        this.settledGeneration = generation;
        this.settledSessionKey = this.sessionKey();
      }
    } finally {
      this.ticking = false;
    }
  }

  /** Writes the recovery snapshot now; also what the page does when it is hidden or closing. */
  async flush(): Promise<void> {
    await this.writeRecovery();
  }

  /**
   * Holds back auto-save and snapshots while the starting patch is still being chosen (a share
   * link or the last session's work is loading): a tick in that window would record the opening
   * patch over the work that is about to come back.
   */
  pauseBackground(): void {
    this.backgroundPaused = true;
  }

  resumeBackground(): void {
    this.backgroundPaused = false;
  }

  private recoveryKey(json: string): string {
    const state = this.session.state();
    return `${state.id ?? ''}\u0000${state.name}\u0000${state.dirty}\u0000${json}`;
  }

  /** Resolves true when the snapshot is current (written, or nothing to write), false when it failed or is held back. */
  private async writeRecovery(): Promise<boolean> {
    if (!this.recoveryEnabled) return true;
    if (this.backgroundPaused) return false;
    const generation = this.currentGeneration();
    if (generation !== null && generation === this.recoveryGeneration && this.sessionKey() === this.recoverySessionKey) {
      return true;
    }
    const json = this.host.getJson();
    const state = this.session.observe(json);
    this.observedGeneration = generation;
    const key = this.recoveryKey(json);
    if (key === this.lastRecoveryKey) {
      this.recoveryGeneration = generation;
      this.recoverySessionKey = this.sessionKey();
      return true;
    }
    try {
      await this.store.saveRecovery({
        json,
        patchId: state.id,
        name: state.name,
        origin: state.origin,
        dirty: state.dirty,
      });
      this.lastRecoveryKey = key;
      this.recoveryGeneration = generation;
      this.recoverySessionKey = this.sessionKey();
      this.recoverySavedAt = Date.now();
      this.recoveryWarned = false;
      return true;
    } catch (error) {
      console.warn('Recovery snapshot failed:', error);
      if (!this.recoveryWarned) {
        this.recoveryWarned = true;
        this.notify(`Your work is not being backed up: ${describeStorageError(error)}`, 8000);
      }
      return false;
    }
  }

  /** When the recovery snapshot was last written (ms since epoch), or null. */
  getRecoverySavedAt(): number | null {
    return this.recoverySavedAt;
  }

  discardRecovery(): Promise<void> {
    this.lastRecoveryKey = '';
    this.recoveryGeneration = null;
    this.settledGeneration = null;
    return this.store.clearRecovery();
  }

  // ---- leaving the page ----------------------------------------------------------------------

  /** `beforeunload` should block: unsaved work, and the user has not already agreed to leave. */
  shouldBlockUnload(): boolean {
    return !this.leaveApproved && this.refreshState().unsaved;
  }

  /**
   * Before a deliberate reload (switching the renderer or audio backend): ask once. A yes also
   * keeps the browser's own unload prompt from asking again for the same navigation.
   */
  confirmLeave(reason: string): boolean {
    if (!this.refreshState().unsaved) return true;
    const ok = this.confirmFn(`You have unsaved changes to "${this.session.name}". ${reason} reloads the page and discards them. Continue?`);
    if (ok) {
      this.leaveApproved = true;
      if (this.leaveTimer) clearTimeout(this.leaveTimer);
      // If the navigation never happens, the guard comes back.
      const timer = setTimeout(() => {
        this.leaveApproved = false;
      }, 5000);
      (timer as { unref?: () => void }).unref?.();
      this.leaveTimer = timer;
    }
    return ok;
  }
}
