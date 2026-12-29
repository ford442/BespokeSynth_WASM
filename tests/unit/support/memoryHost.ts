import type { PatchStore, RecoverySnapshot, StoredPatch } from '../../../src/patchStorage.ts';
import type { PatchHost } from '../../../src/patch/patchSession.ts';

export const SAMPLE_A = 'a'.repeat(64);
export const SAMPLE_B = 'b'.repeat(64);

export const statePatch = (fields: Record<string, unknown> = {}): string =>
  JSON.stringify({ format: 'bespokesynth-wasm-state', modules: [], ...fields });

/** A PatchStore in memory, with switches to make writes fail the way a full disk does. */
export class MemoryStore implements PatchStore {
  patches = new Map<string, StoredPatch>();
  recovery: RecoverySnapshot | null = null;
  failSaves = false;
  failRecovery = false;
  saveCalls: Array<{ name: string; id?: string }> = [];
  recoveryWrites = 0;
  private clock = 1000;
  private counter = 0;

  async list(): Promise<StoredPatch[]> {
    return [...this.patches.values()].sort((a, b) => b.updatedAt - a.updatedAt);
  }

  async get(id: string): Promise<StoredPatch | undefined> {
    return this.patches.get(id);
  }

  async save(name: string, json: string, id?: string): Promise<StoredPatch> {
    this.saveCalls.push({ name, id });
    if (this.failSaves) throw new DOMException('The quota has been exceeded.', 'QuotaExceededError');
    const patch: StoredPatch = { id: id ?? `id-${++this.counter}`, name: name.trim() || 'Untitled patch', json, updatedAt: ++this.clock };
    this.patches.set(patch.id, patch);
    return patch;
  }

  async remove(id: string): Promise<void> {
    this.patches.delete(id);
  }

  async saveRecovery(snapshot: Omit<RecoverySnapshot, 'savedAt'>): Promise<void> {
    if (this.failRecovery) throw new DOMException('The quota has been exceeded.', 'QuotaExceededError');
    this.recoveryWrites++;
    this.recovery = { ...snapshot, savedAt: Date.now() };
  }

  async loadRecovery(): Promise<RecoverySnapshot | null> {
    return this.recovery;
  }

  async clearRecovery(): Promise<void> {
    this.recovery = null;
  }
}

export interface MemoryHostOptions {
  /** Report an edit generation like the module does (`bespoke_get_edit_generation`); omitted = none. */
  generation?: boolean;
  /** Applied to loaded JSON before it becomes the module's state (clamping, defaults...). */
  normalize?: (json: string) => string;
  /** Hashes the OPFS has; every other hash reported by a patch is missing. */
  samples?: string[];
}

export class MemoryHost implements PatchHost {
  json: string;
  loads: string[] = [];
  desktopImports = 0;
  bundledLoads: string[] = [];
  restoreRequests: string[][] = [];
  acceptLoads = true;
  throwOnRestore = false;
  placeholders = 0;
  /** How often the view was fitted to an opened patch. */
  fits = 0;
  /** Resolved by the test to let a pending sample restore finish (race tests). */
  gate: Promise<void> | null = null;
  private readonly options: MemoryHostOptions;

  constructor(initial = statePatch({ bpm: 120 }), options: MemoryHostOptions = {}) {
    this.json = initial;
    this.options = options;
  }

  /** How many times the session serialized the patch: what the idle tick must keep at zero. */
  getJsonCalls = 0;
  private generation = 1;

  getJson(): string {
    this.getJsonCalls++;
    return this.json;
  }

  editGeneration(): number | null {
    return this.options.generation ? this.generation : null;
  }

  /** The user edits the patch on the canvas. */
  edit(fields: Record<string, unknown>): void {
    this.json = statePatch({ ...(JSON.parse(this.json) as Record<string, unknown>), ...fields });
    this.generation++;
  }

  loadJson(json: string): boolean {
    this.loads.push(json);
    if (!this.acceptLoads) return false;
    this.json = this.options.normalize ? this.options.normalize(json) : json;
    this.generation++;
    return true;
  }

  loadBundled(path: string): boolean {
    this.bundledLoads.push(path);
    this.json = statePatch({ bundled: path });
    this.generation++;
    return true;
  }

  fitView(): void {
    this.fits++;
  }

  importDesktop(): boolean {
    this.desktopImports++;
    this.json = statePatch({ desktop: true });
    this.generation++;
    return this.acceptLoads;
  }

  async restoreSamples(hashes: string[]): Promise<{ restored: string[]; missing: string[] }> {
    this.restoreRequests.push(hashes);
    if (this.throwOnRestore) throw new Error('OPFS unavailable');
    if (this.gate) await this.gate;
    const have = new Set(this.options.samples ?? []);
    return { restored: hashes.filter((h) => have.has(h)), missing: hashes.filter((h) => !have.has(h)) };
  }

  placeholderNotice(): string {
    return this.placeholders > 0 ? ` - ${this.placeholders} unsupported module${this.placeholders === 1 ? '' : 's'} kept as placeholders` : '';
  }
}

export const withSample = (hash: string, fields: Record<string, unknown> = {}): string =>
  statePatch({ modules: [{ id: 1, type: 'sampler', extras: { sampleHash: hash } }], ...fields });
