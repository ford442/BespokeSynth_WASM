export interface StoredPatch {
  id: string;
  name: string;
  json: string;
  updatedAt: number;
}

/**
 * The always-on copy of the working patch. One record, replaced on every change, restored at
 * startup when the page was reloaded or crashed with work in it.
 */
export interface RecoverySnapshot {
  json: string;
  /** The browser-stored patch the session saves to; null when it was never saved. */
  patchId: string | null;
  name: string;
  origin: string;
  /** Whether the session differed from its saved/loaded state when this was taken. */
  dirty: boolean;
  savedAt: number;
}

const DB_NAME = 'bespokesynth-wasm';
const DB_VERSION = 2;
const STORE_NAME = 'patches';
const RECOVERY_STORE = 'recovery';
const RECOVERY_KEY = 'current';
const MAX_PATCH_BYTES = 5 * 1024 * 1024;

/** Shown in the saved-patches dropdown when IndexedDB has no entries. */
export const PATCH_EMPTY_PLACEHOLDER = 'No saved patches yet';

/** Default name for browser auto-save when the user does not choose one. */
export const PATCH_DEFAULT_AUTOSAVE_NAME = 'Auto-saved patch';

function utf8Length(text: string): number {
  return new TextEncoder().encode(text).length;
}

export function validatePatchJson(json: string): void {
  if (!json || utf8Length(json) > MAX_PATCH_BYTES) throw new Error('Patch exceeds the 5 MB limit');
  const data: unknown = JSON.parse(json);
  if (!data || typeof data !== 'object' || Array.isArray(data)) throw new Error('Patch must contain a JSON object');
}

/** A quota or write failure in words a person can act on; other errors keep their own message. */
export function describeStorageError(error: unknown): string {
  const name = (error as { name?: string } | null)?.name ?? '';
  if (name === 'QuotaExceededError') return 'Browser storage is full: delete saved patches or free disk space';
  if (name === 'InvalidStateError' || name === 'SecurityError') {
    return 'Browser storage is unavailable (private mode or blocked by settings)';
  }
  return error instanceof Error ? error.message : String(error);
}

function defaultFactory(): IDBFactory {
  if (typeof indexedDB === 'undefined') throw new Error('IndexedDB is not available in this browser');
  return indexedDB;
}

function openDatabase(factory: IDBFactory): Promise<IDBDatabase> {
  return new Promise((resolve, reject) => {
    const request = factory.open(DB_NAME, DB_VERSION);
    request.onupgradeneeded = () => {
      const db = request.result;
      if (!db.objectStoreNames.contains(STORE_NAME)) db.createObjectStore(STORE_NAME, { keyPath: 'id' });
      if (!db.objectStoreNames.contains(RECOVERY_STORE)) db.createObjectStore(RECOVERY_STORE);
    };
    request.onsuccess = () => {
      const db = request.result;
      // Another tab upgrading the schema must not wait on this one forever.
      db.onversionchange = () => db.close();
      resolve(db);
    };
    request.onblocked = () => reject(new Error('Patch storage is blocked by another tab: close it and retry'));
    request.onerror = () => reject(request.error ?? new Error('Unable to open patch storage'));
  });
}

/**
 * Runs one transaction and settles when it COMMITS (`oncomplete`), not when its request
 * succeeds: a quota failure aborts the transaction after the request already reported success,
 * and resolving early would tell the user a patch was saved that was not.
 */
function transact<T>(
  db: IDBDatabase,
  stores: string | string[],
  mode: IDBTransactionMode,
  work: (tx: IDBTransaction) => IDBRequest<T>,
): Promise<T> {
  return new Promise<T>((resolve, reject) => {
    let tx: IDBTransaction;
    let request: IDBRequest<T>;
    try {
      tx = db.transaction(stores, mode);
      request = work(tx);
    } catch (error) {
      reject(error instanceof Error ? error : new Error(String(error)));
      return;
    }
    tx.oncomplete = () => resolve(request.result);
    tx.onabort = () => reject(tx.error ?? request.error ?? new Error('Patch storage transaction aborted'));
    tx.onerror = () => {
      // The abort event follows and rejects; this only keeps the error from going unhandled.
    };
  });
}

/** The operations the session needs, so tests can substitute memory. */
export interface PatchStore {
  list(): Promise<StoredPatch[]>;
  get(id: string): Promise<StoredPatch | undefined>;
  save(name: string, json: string, id?: string): Promise<StoredPatch>;
  remove(id: string): Promise<void>;
  saveRecovery(snapshot: Omit<RecoverySnapshot, 'savedAt'>): Promise<void>;
  loadRecovery(): Promise<RecoverySnapshot | null>;
  clearRecovery(): Promise<void>;
}

export class PatchStorage implements PatchStore {
  private readonly factory: () => IDBFactory;

  constructor(factory?: IDBFactory) {
    this.factory = factory ? () => factory : defaultFactory;
  }

  private async withDb<T>(use: (db: IDBDatabase) => Promise<T>): Promise<T> {
    const db = await openDatabase(this.factory());
    try {
      return await use(db);
    } finally {
      db.close();
    }
  }

  list(): Promise<StoredPatch[]> {
    return this.withDb(async (db) => {
      const patches = await transact(db, STORE_NAME, 'readonly', (tx) => tx.objectStore(STORE_NAME).getAll());
      return (patches as StoredPatch[]).sort((a, b) => b.updatedAt - a.updatedAt);
    });
  }

  get(id: string): Promise<StoredPatch | undefined> {
    return this.withDb(async (db) => {
      const patch = await transact(db, STORE_NAME, 'readonly', (tx) => tx.objectStore(STORE_NAME).get(id));
      return patch as StoredPatch | undefined;
    });
  }

  async save(name: string, json: string, id?: string): Promise<StoredPatch> {
    validatePatchJson(json);
    const patch: StoredPatch = {
      id: id ?? crypto.randomUUID(),
      name: name.trim() || 'Untitled patch',
      json,
      updatedAt: Date.now(),
    };
    await this.withDb((db) => transact(db, STORE_NAME, 'readwrite', (tx) => tx.objectStore(STORE_NAME).put(patch)));
    return patch;
  }

  remove(id: string): Promise<void> {
    return this.withDb(async (db) => {
      await transact(db, STORE_NAME, 'readwrite', (tx) => tx.objectStore(STORE_NAME).delete(id));
    });
  }

  async saveRecovery(snapshot: Omit<RecoverySnapshot, 'savedAt'>): Promise<void> {
    validatePatchJson(snapshot.json);
    const record: RecoverySnapshot = { ...snapshot, savedAt: Date.now() };
    await this.withDb((db) =>
      transact(db, RECOVERY_STORE, 'readwrite', (tx) => tx.objectStore(RECOVERY_STORE).put(record, RECOVERY_KEY)),
    );
  }

  loadRecovery(): Promise<RecoverySnapshot | null> {
    return this.withDb(async (db) => {
      const record = (await transact(db, RECOVERY_STORE, 'readonly', (tx) =>
        tx.objectStore(RECOVERY_STORE).get(RECOVERY_KEY),
      )) as Partial<RecoverySnapshot> | undefined;
      if (!record || typeof record.json !== 'string') return null;
      return {
        json: record.json,
        patchId: typeof record.patchId === 'string' ? record.patchId : null,
        name: typeof record.name === 'string' ? record.name : 'Untitled patch',
        origin: typeof record.origin === 'string' ? record.origin : 'recovery',
        dirty: record.dirty !== false,
        savedAt: typeof record.savedAt === 'number' ? record.savedAt : 0,
      };
    });
  }

  clearRecovery(): Promise<void> {
    return this.withDb(async (db) => {
      await transact(db, RECOVERY_STORE, 'readwrite', (tx) => tx.objectStore(RECOVERY_STORE).delete(RECOVERY_KEY));
    });
  }
}

let persistRequest: Promise<boolean> | null = null;

/**
 * Asks the browser to exempt this origin's storage from eviction. Without it, a saved patch can
 * vanish under storage pressure (Safari also drops idle sites after seven days). Chromium grants it
 * silently for engaged sites; Firefox shows a prompt, so this runs after the first user-initiated
 * save, never at load. Resolves false where unsupported or refused.
 */
export function requestPersistentStorage(
  manager: Pick<StorageManager, 'persist' | 'persisted'> | undefined = typeof navigator === 'undefined'
    ? undefined
    : navigator.storage,
): Promise<boolean> {
  if (!manager || typeof manager.persist !== 'function') return Promise.resolve(false);
  persistRequest ??= (async () => {
    try {
      if (typeof manager.persisted === 'function' && (await manager.persisted())) return true;
      return await manager.persist();
    } catch {
      return false;
    }
  })();
  return persistRequest;
}

/** Test hook: forget the memoized answer. */
export function resetPersistentStorageRequest(): void {
  persistRequest = null;
}

export { MAX_PATCH_BYTES };
