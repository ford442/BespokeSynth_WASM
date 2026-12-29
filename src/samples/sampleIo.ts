import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { getSampleBlob, putSampleBlob, sha256Hex } from './opfsStore';
import { describeStorageError } from '../patchStorage';
import { importTuningFile, tuningKindForFile } from './tuningIo';
import { wasmMalloc } from '../app/wasmStrings';
import { isMidiFile } from '../clips/midiImport';

function writeHeapBytes(module: BespokeSynthModule, bytes: Uint8Array): number {
  const ptr = wasmMalloc(module, bytes.byteLength);
  module.HEAPU8.set(bytes, ptr);
  return ptr;
}

export function loadSampleIntoWasm(
  module: BespokeSynthModule,
  bytes: Uint8Array,
  name: string,
): { sampleId: number; hash: string } {
  const dataPtr = writeHeapBytes(module, bytes);
  const namePtr = module.stringToNewUTF8(name);
  try {
    const sampleId = module._bespoke_load_sample(dataPtr, bytes.byteLength, namePtr);
    if (sampleId < 0) return { sampleId, hash: '' };
    const hashPtr = module._bespoke_get_sample_hash(sampleId);
    const hash = hashPtr ? module.UTF8ToString(hashPtr) : '';
    return { sampleId, hash };
  } finally {
    module._free(dataPtr);
    module._free(namePtr);
  }
}

export function assignSampleToModule(module: BespokeSynthModule, moduleId: number, hash: string): boolean {
  const hashPtr = module.stringToNewUTF8(hash);
  try {
    return module._bespoke_assign_sample(moduleId, hashPtr) === 1;
  } finally {
    module._free(hashPtr);
  }
}

export function findOrCreateSampler(module: BespokeSynthModule, x = 220, y = 220): number {
  const typePtr = module.stringToNewUTF8('sampler');
  try {
    const existing = module._bespoke_find_first_module(typePtr);
    if (existing >= 0) return existing;
    if (!module.ccall) return -1;
    const created = module.ccall('bespoke_create_module', 'number', ['string', 'number', 'number'], ['sampler', x, y]);
    return typeof created === 'number' ? created : -1;
  } finally {
    module._free(typePtr);
  }
}

export interface SampleImportResult {
  /** The loaded sample's id; negative when the bytes did not decode. */
  sampleId: number;
  /** Whether the bytes reached the Origin Private File System (a patch reload can find them there). */
  persisted: boolean;
  /** Why persisting failed, when it did. The sample still plays this session. */
  persistError?: string;
}

/** What import needs from the browser, so it can be exercised without one. */
export interface SampleImportDeps {
  hash(buffer: ArrayBuffer): Promise<string>;
  put(hash: string, buffer: ArrayBuffer, name: string): Promise<void>;
}

const defaultImportDeps: SampleImportDeps = { hash: sha256Hex, put: putSampleBlob };

/**
 * Loads a sample into the graph first, then keeps a copy for later sessions. Persisting is best
 * effort: a full disk, private mode or a missing OPFS must not stop a sample that decoded fine
 * from playing now. Undecodable bytes are never persisted.
 */
export async function importAudioFileDetailed(
  module: BespokeSynthModule,
  file: Pick<File, 'name' | 'arrayBuffer'>,
  deps: SampleImportDeps = defaultImportDeps,
): Promise<SampleImportResult> {
  const buffer = await file.arrayBuffer();
  const loaded = loadSampleIntoWasm(module, new Uint8Array(buffer), file.name);
  if (loaded.sampleId < 0) return { sampleId: loaded.sampleId, persisted: false };

  const samplerId = findOrCreateSampler(module);
  if (samplerId >= 0 && loaded.hash) {
    assignSampleToModule(module, samplerId, loaded.hash);
  }

  try {
    await deps.put(loaded.hash || (await deps.hash(buffer)), buffer, file.name);
    return { sampleId: loaded.sampleId, persisted: true };
  } catch (error) {
    console.warn('Sample loaded but could not be saved for later sessions:', error);
    return {
      sampleId: loaded.sampleId,
      persisted: false,
      persistError: describeStorageError(error),
    };
  }
}

export async function importAudioFile(module: BespokeSynthModule, file: File): Promise<number> {
  return (await importAudioFileDetailed(module, file)).sampleId;
}

export interface SampleRestoreResult {
  restored: string[];
  /** Hashes the store does not have (never saved on this device, evicted, or truncated). */
  missing: string[];
}

/** Loads each hash from the store into the module; one bad sample never stops the others. */
export async function restorePatchSamples(
  module: BespokeSynthModule,
  hashes: string[],
  get: typeof getSampleBlob = getSampleBlob,
): Promise<SampleRestoreResult> {
  const result: SampleRestoreResult = { restored: [], missing: [] };
  for (const hash of hashes) {
    try {
      const stored = await get(hash);
      if (stored && loadSampleIntoWasm(module, new Uint8Array(stored.bytes), stored.name).sampleId >= 0) {
        result.restored.push(hash);
        continue;
      }
    } catch (error) {
      console.warn(`Sample ${hash.slice(0, 8)} could not be restored:`, error);
    }
    result.missing.push(hash);
  }
  return result;
}

/** Files dropped on the canvas: samples, .scl/.kbm tunings and, handed to `onMidiFile`, MIDI files. */
export function installSampleDropTarget(
  canvas: HTMLCanvasElement,
  getModule: () => BespokeSynthModule | null,
  onStatus?: (message: string) => void,
  onMidiFile?: (file: File, at: { x: number; y: number }) => void,
): void {
  const onDragOver = (event: DragEvent) => {
    if (!event.dataTransfer?.types.includes('Files')) return;
    event.preventDefault();
    canvas.classList.add('sample-drop-active');
  };
  const onDragLeave = () => canvas.classList.remove('sample-drop-active');
  const onDrop = (event: DragEvent) => {
    event.preventDefault();
    canvas.classList.remove('sample-drop-active');
    const module = getModule();
    const file = event.dataTransfer?.files[0];
    if (!module || !file) return;
    if (onMidiFile && isMidiFile(file.name)) {
      const rect = canvas.getBoundingClientRect();
      onMidiFile(file, { x: event.clientX - rect.left, y: event.clientY - rect.top });
      return;
    }
    // .scl / .kbm share the drop target: they retune the Scale module.
    if (tuningKindForFile(file.name)) {
      void importTuningFile(module, file).then((result) =>
        onStatus?.(result.ok ? `Tuning: ${file.name}` : `Tuning rejected: ${result.error}`),
      );
      return;
    }
    void importAudioFileDetailed(module, file)
      .then((result) => onStatus?.(importStatusMessage(file.name, result)))
      .catch((error: unknown) => {
        console.error('Sample import failed', error);
        onStatus?.('Sample import failed');
      });
  };
  canvas.addEventListener('dragover', onDragOver);
  canvas.addEventListener('dragleave', onDragLeave);
  canvas.addEventListener('drop', onDrop);
}

/** The toast text for an import: decoded or not, and whether it will survive a reload. */
export function importStatusMessage(name: string, result: SampleImportResult): string {
  if (result.sampleId < 0) return `Could not decode ${name}`;
  if (!result.persisted) return `Loaded ${name} (not saved for later sessions: ${result.persistError ?? 'storage failed'})`;
  return `Loaded ${name}`;
}

/** Picks a file and imports it: a sample, or a .scl/.kbm tuning (reported as sampleId 0 on success). */
export function promptForAudioFile(module: BespokeSynthModule): Promise<SampleImportResult & { name?: string }> {
  return new Promise((resolve) => {
    const failed: SampleImportResult = { sampleId: -1, persisted: false };
    const input = document.createElement('input');
    input.type = 'file';
    input.accept = 'audio/wav,audio/flac,audio/mpeg,audio/mp3,.wav,.flac,.mp3,.scl,.kbm';
    input.addEventListener('change', () => {
      const file = input.files?.[0];
      if (!file) {
        resolve(failed);
        return;
      }
      if (tuningKindForFile(file.name)) {
        void importTuningFile(module, file).then((result) =>
          resolve({ sampleId: result.ok ? 0 : -1, persisted: true, name: file.name }),
        );
        return;
      }
      void importAudioFileDetailed(module, file)
        .then((result) => resolve({ ...result, name: file.name }))
        .catch(() => resolve({ ...failed, name: file.name }));
    });
    input.addEventListener('cancel', () => resolve(failed), { once: true });
    input.click();
  });
}
