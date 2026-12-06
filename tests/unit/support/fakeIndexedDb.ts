/**
 * A small in-memory IndexedDB for tests: just enough of IDBFactory / IDBDatabase / IDBTransaction
 * for src/patchStorage.ts, with the one behavior that matters here modelled faithfully - writes
 * apply when the transaction COMMITS, request `onsuccess` fires before that, and a commit can fail
 * (`failCommits`), which aborts the transaction with a QuotaExceededError.
 */

type Handler = ((event: unknown) => void) | null;

class FakeRequest<T> {
  result!: T;
  error: DOMException | null = null;
  onsuccess: Handler = null;
  onerror: Handler = null;
  onupgradeneeded: Handler = null;
  onblocked: Handler = null;
}

interface StoreData {
  keyPath: string | null;
  rows: Map<unknown, unknown>;
}

class FakeTransaction {
  oncomplete: Handler = null;
  onabort: Handler = null;
  onerror: Handler = null;
  error: DOMException | null = null;
  private readonly steps: Array<() => void> = [];
  private readonly writes: Array<() => void> = [];

  private readonly db: FakeDatabase;
  private readonly names: string[];
  readonly mode: 'readonly' | 'readwrite';

  constructor(db: FakeDatabase, names: string[], mode: 'readonly' | 'readwrite') {
    this.db = db;
    this.names = names;
    this.mode = mode;
    setTimeout(() => this.run(), 0);
  }

  objectStore(name: string) {
    const data = this.db.stores.get(name);
    if (!this.names.includes(name) || !data) throw new DOMException(`No object store ${name}`, 'NotFoundError');
    const request = <T>(read: () => T, write?: () => void): FakeRequest<T> => {
      if (write && this.mode !== 'readwrite') throw new DOMException('read-only transaction', 'ReadOnlyError');
      const req = new FakeRequest<T>();
      this.steps.push(() => {
        req.result = read();
        req.onsuccess?.({ target: req });
      });
      if (write) this.writes.push(write);
      return req;
    };
    const keyOf = (value: unknown, key?: unknown) =>
      data.keyPath ? (value as Record<string, unknown>)[data.keyPath] : key;
    return {
      put: (value: unknown, key?: unknown) => {
        const k = keyOf(value, key);
        return request(
          () => k,
          () => data.rows.set(k, structuredClone(value)),
        );
      },
      get: (key: unknown) => request(() => structuredClone(data.rows.get(key))),
      getAll: () => request(() => [...data.rows.values()].map((row) => structuredClone(row))),
      delete: (key: unknown) =>
        request(
          () => undefined,
          () => data.rows.delete(key),
        ),
    };
  }

  private run(): void {
    for (const step of this.steps) step();
    setTimeout(() => this.commit(), 0);
  }

  private commit(): void {
    if (this.mode === 'readwrite' && this.db.factory.failCommits > 0) {
      this.db.factory.failCommits--;
      this.error = new DOMException('The quota has been exceeded.', 'QuotaExceededError');
      this.onerror?.({ target: this });
      this.onabort?.({ target: this });
      return;
    }
    for (const write of this.writes) write();
    this.oncomplete?.({ target: this });
  }
}

class FakeDatabase {
  readonly stores = new Map<string, StoreData>();
  version = 0;
  closed = false;
  onversionchange: Handler = null;

  readonly factory: FakeIndexedDb;

  constructor(factory: FakeIndexedDb) {
    this.factory = factory;
  }

  get objectStoreNames() {
    return { contains: (name: string) => this.stores.has(name) };
  }

  createObjectStore(name: string, options?: { keyPath?: string }) {
    this.stores.set(name, { keyPath: options?.keyPath ?? null, rows: new Map() });
  }

  transaction(names: string | string[], mode: 'readonly' | 'readwrite' = 'readonly') {
    if (this.closed) throw new DOMException('The database connection is closing.', 'InvalidStateError');
    return new FakeTransaction(this, Array.isArray(names) ? names : [names], mode);
  }

  close(): void {
    this.closed = true;
    this.factory.openConnections--;
  }
}

export class FakeIndexedDb {
  /** The next N readwrite transactions abort at commit with a QuotaExceededError. */
  failCommits = 0;
  openConnections = 0;
  /** Set to make `open` report `onblocked` instead of succeeding. */
  blockOpen = false;
  private readonly databases = new Map<string, FakeDatabase>();

  /** Pre-populates a database at `version`, as an older release of the app would have left it. */
  seed(name: string, version: number, stores: Record<string, { keyPath?: string; rows: Array<[unknown, unknown]> }>): void {
    const db = new FakeDatabase(this);
    db.version = version;
    for (const [storeName, spec] of Object.entries(stores)) {
      db.createObjectStore(storeName, { keyPath: spec.keyPath });
      for (const [key, value] of spec.rows) db.stores.get(storeName)!.rows.set(key, value);
    }
    this.databases.set(name, db);
  }

  stored(name: string, store: string): Map<unknown, unknown> | undefined {
    return this.databases.get(name)?.stores.get(store)?.rows;
  }

  storeNames(name: string): string[] {
    return [...(this.databases.get(name)?.stores.keys() ?? [])];
  }

  open(name: string, version = 1): IDBOpenDBRequest {
    const request = new FakeRequest<FakeDatabase>();
    setTimeout(() => {
      if (this.blockOpen) {
        request.onblocked?.({ target: request });
        return;
      }
      let db = this.databases.get(name);
      if (!db || db.version < version) {
        const created = db ?? new FakeDatabase(this);
        const upgrading = db !== undefined;
        created.version = version;
        this.databases.set(name, created);
        db = created;
        request.result = created;
        request.onupgradeneeded?.({ target: request, oldVersion: upgrading ? 1 : 0, newVersion: version });
      }
      // A fresh handle per open, sharing the stores, so close() is per connection.
      const connection = new FakeDatabase(this);
      connection.version = db.version;
      for (const [storeName, data] of db.stores) connection.stores.set(storeName, data);
      this.openConnections++;
      request.result = connection;
      request.onsuccess?.({ target: request });
    }, 0);
    return request as unknown as IDBOpenDBRequest;
  }
}

export function fakeFactory(db: FakeIndexedDb): IDBFactory {
  return db as unknown as IDBFactory;
}
