import type { BespokeSynthModule } from '../../../wasm/types/bespoke-synth';

/**
 * Just enough of the WASM module for the sample and patch glue: a byte heap with a bump allocator,
 * C-string helpers and the sample/sampler exports, recording what the app called.
 */
export interface FakeModuleOptions {
  /** Sample ids `_bespoke_load_sample` returns, per call; defaults to counting up from 0. */
  loadSample?: (bytes: Uint8Array, name: string) => number;
  hashFor?: (sampleId: number) => string;
  samplerId?: number;
}

export interface FakeModule {
  module: BespokeSynthModule;
  loaded: Array<{ name: string; size: number }>;
  assigned: Array<{ moduleId: number; hash: string }>;
  freed: number[];
}

export function createFakeModule(options: FakeModuleOptions = {}): FakeModule {
  const heap = new Uint8Array(1 << 20);
  let next = 16;
  const state: FakeModule = { module: null as unknown as BespokeSynthModule, loaded: [], assigned: [], freed: [] };
  let counter = 0;

  const writeString = (text: string): number => {
    const bytes = new TextEncoder().encode(text);
    const ptr = next;
    heap.set(bytes, ptr);
    heap[ptr + bytes.length] = 0;
    next += bytes.length + 1;
    return ptr;
  };
  const readString = (ptr: number): string => {
    let end = ptr;
    while (heap[end] !== 0) end++;
    return new TextDecoder().decode(heap.subarray(ptr, end));
  };

  const fake = {
    HEAPU8: heap,
    _malloc: (size: number) => {
      const ptr = next;
      next += size + 8;
      return ptr;
    },
    _free: (ptr: number) => {
      state.freed.push(ptr);
    },
    stringToNewUTF8: writeString,
    UTF8ToString: readString,
    _bespoke_load_sample: (ptr: number, size: number, namePtr: number) => {
      const name = readString(namePtr);
      const bytes = heap.slice(ptr, ptr + size);
      state.loaded.push({ name, size });
      return options.loadSample ? options.loadSample(bytes, name) : counter++;
    },
    _bespoke_get_sample_hash: (sampleId: number) => writeString(options.hashFor?.(sampleId) ?? `${'ab'.repeat(31)}${String(sampleId).padStart(2, '0')}`),
    _bespoke_find_first_module: () => options.samplerId ?? 7,
    _bespoke_assign_sample: (moduleId: number, hashPtr: number) => {
      state.assigned.push({ moduleId, hash: readString(hashPtr) });
      return 1;
    },
  };
  state.module = fake as unknown as BespokeSynthModule;
  return state;
}
