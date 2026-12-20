/**
 * A small in-memory Origin Private File System: directories, files, sync access handles (with the
 * exclusive lock the real one takes) and writable streams. Enough for the take writer and take store.
 */

class FakeFileData {
  bytes = new Uint8Array(0);
  locked = false;

  writeAt(data: Uint8Array, at: number): void {
    const end = at + data.byteLength;
    if (end > this.bytes.length) {
      const grown = new Uint8Array(end);
      grown.set(this.bytes);
      this.bytes = grown;
    }
    this.bytes.set(data, at);
  }
}

function toBytes(data: ArrayBuffer | ArrayBufferView): Uint8Array {
  return data instanceof ArrayBuffer ? new Uint8Array(data) : new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
}

export class FakeFileHandle {
  readonly kind = 'file';
  readonly name: string;
  readonly data: FakeFileData;
  private readonly sync: boolean;

  constructor(name: string, data: FakeFileData, sync: boolean) {
    this.name = name;
    this.data = data;
    this.sync = sync;
    if (!sync) (this as { createSyncAccessHandle?: unknown }).createSyncAccessHandle = undefined;
  }

  async createSyncAccessHandle() {
    if (!this.sync) throw new Error('no sync access handles here');
    if (this.data.locked) throw new Error('NoModificationAllowedError: the file is locked');
    this.data.locked = true;
    const data = this.data;
    return {
      write(buffer: ArrayBuffer | ArrayBufferView, options: { at?: number } = {}) {
        const bytes = toBytes(buffer);
        data.writeAt(bytes, options.at ?? 0);
        return bytes.byteLength;
      },
      truncate(size: number) {
        data.bytes = data.bytes.slice(0, size);
      },
      getSize: () => data.bytes.length,
      flush() {},
      close() {
        data.locked = false;
      },
    };
  }

  async createWritable(options: { keepExistingData?: boolean } = {}) {
    if (this.data.locked) throw new Error('NoModificationAllowedError: the file is locked');
    const data = this.data;
    if (!options.keepExistingData) data.bytes = new Uint8Array(0);
    return {
      async write(chunk: { type: 'write'; position: number; data: ArrayBuffer | ArrayBufferView }) {
        data.writeAt(toBytes(chunk.data), chunk.position);
      },
      async close() {},
    };
  }

  async getFile(): Promise<Blob> {
    if (this.data.locked) throw new Error('NoModificationAllowedError: the file is locked');
    return new Blob([this.data.bytes.slice()]);
  }
}

export class FakeDirectoryHandle {
  readonly kind = 'directory';
  readonly name: string;
  readonly children = new Map<string, FakeDirectoryHandle | FakeFileHandle>();
  private readonly sync: boolean;

  constructor(name: string, sync = true) {
    this.name = name;
    this.sync = sync;
  }

  async getDirectoryHandle(name: string, options: { create?: boolean } = {}): Promise<FakeDirectoryHandle> {
    const existing = this.children.get(name);
    if (existing instanceof FakeDirectoryHandle) return existing;
    if (existing || !options.create) throw new Error(`NotFoundError: ${name}`);
    const dir = new FakeDirectoryHandle(name, this.sync);
    this.children.set(name, dir);
    return dir;
  }

  async getFileHandle(name: string, options: { create?: boolean } = {}): Promise<FakeFileHandle> {
    const existing = this.children.get(name);
    if (existing instanceof FakeFileHandle) return existing;
    if (existing || !options.create) throw new Error(`NotFoundError: ${name}`);
    const file = new FakeFileHandle(name, new FakeFileData(), this.sync);
    this.children.set(name, file);
    return file;
  }

  async removeEntry(name: string, options: { recursive?: boolean } = {}): Promise<void> {
    const entry = this.children.get(name);
    if (!entry) throw new Error(`NotFoundError: ${name}`);
    if (entry instanceof FakeDirectoryHandle && entry.children.size > 0 && !options.recursive) {
      throw new Error('InvalidModificationError: not empty');
    }
    this.children.delete(name);
  }

  async *entries(): AsyncIterableIterator<[string, FakeDirectoryHandle | FakeFileHandle]> {
    for (const entry of [...this.children]) yield entry;
  }

  /** Test helper: a file's bytes by path ("dir/file"). */
  bytesAt(path: string): Uint8Array | null {
    const parts = path.split('/');
    let children = this.children;
    for (const part of parts.slice(0, -1)) {
      const next = children.get(part);
      if (!(next instanceof FakeDirectoryHandle)) return null;
      children = next.children;
    }
    const file = children.get(parts[parts.length - 1]);
    return file instanceof FakeFileHandle ? file.data.bytes : null;
  }
}

/** Puts a fresh OPFS behind navigator.storage.getDirectory(); restore() puts the old navigator back. */
export function installFakeOpfs(options: { sync?: boolean } = {}): { root: FakeDirectoryHandle; restore(): void } {
  const root = new FakeDirectoryHandle('', options.sync ?? true);
  const original = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
  Object.defineProperty(globalThis, 'navigator', {
    value: { storage: { getDirectory: async () => root } },
    configurable: true,
  });
  return {
    root,
    restore() {
      if (original) Object.defineProperty(globalThis, 'navigator', original);
    },
  };
}
