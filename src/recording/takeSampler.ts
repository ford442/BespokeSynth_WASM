import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readJson } from '../app/wasmStrings';
import { putSampleBlob } from '../samples/opfsStore';
import { assignSampleToModule, findOrCreateSampler, loadSampleIntoWasm } from '../samples/sampleIo';
import { TAKE_DRAG_TYPE, parseTakeDragPayload, readTakeFile } from './takeStore';

/**
 * A take bigger than this stays a file: the sampler decodes it into the WASM heap, next to the
 * 256 MB sample budget (about 5 minutes of 48 kHz stereo float).
 */
export const TAKE_SAMPLER_MAX_BYTES = 128 * 1024 * 1024;

/** Where a take should land: the sampler under the drop point, or a new one placed there. */
export interface TakeDropTarget {
  moduleId: number;
  type: string;
  worldX: number;
  worldY: number;
}

export interface TakeToSamplerResult {
  ok: boolean;
  samplerId: number;
  /** True when a sampler was created for the take. */
  created: boolean;
  /** Whether the bytes reached the sample store (a saved patch then finds them again). */
  persisted: boolean;
  /** The sample's content hash (what the patch's sampler stores), "" on failure. */
  hash: string;
  message: string;
}

export interface TakeSamplerDeps {
  read(takeId: string, file: string): Promise<Blob | null>;
  put(hash: string, buffer: ArrayBuffer, name: string): Promise<void>;
}

const defaultDeps: TakeSamplerDeps = { read: readTakeFile, put: putSampleBlob };

/** The canvas spot under CSS pixel (x, y) of the canvas; null over the header or outside the canvas view. */
export function takeDropTarget(module: BespokeSynthModule, x: number, y: number): TakeDropTarget | null {
  const target = readJson<Partial<TakeDropTarget>>(module, module._bespoke_drop_target_json(x, y), {});
  if (typeof target.worldX !== 'number' || typeof target.worldY !== 'number') return null;
  return {
    moduleId: typeof target.moduleId === 'number' ? target.moduleId : -1,
    type: typeof target.type === 'string' ? target.type : '',
    worldX: target.worldX,
    worldY: target.worldY,
  };
}

function createSampler(module: BespokeSynthModule, x: number, y: number): number {
  if (!module.ccall) return -1;
  const created = module.ccall('bespoke_create_module', 'number', ['string', 'number', 'number'], ['sampler', x, y]);
  return typeof created === 'number' ? created : -1;
}

/**
 * Loads one WAV of a take into a Sampler: the one under `target`, a new one at `target`'s spot, or
 * (no target) the patch's first sampler, made if there is none. The bytes also go to the sample
 * store by content hash, so a patch saved with the sampler reloads the take like any sample.
 */
export async function loadTakeIntoSampler(
  module: BespokeSynthModule,
  takeId: string,
  file: string,
  sampleName: string,
  target: TakeDropTarget | null = null,
  deps: TakeSamplerDeps = defaultDeps,
): Promise<TakeToSamplerResult> {
  const fail = (message: string): TakeToSamplerResult => ({ ok: false, samplerId: -1, created: false, persisted: false, hash: '', message });
  if (!file.endsWith('.wav')) return fail('Only a take\'s WAV files load into a Sampler');
  const blob = await deps.read(takeId, file);
  if (!blob) return fail('That take file is gone');
  if (blob.size > TAKE_SAMPLER_MAX_BYTES) {
    return fail(`That take is too long for a Sampler (${Math.round(blob.size / (1024 * 1024))} MB); download it instead`);
  }
  const buffer = await blob.arrayBuffer();
  const loaded = loadSampleIntoWasm(module, new Uint8Array(buffer), sampleName);
  if (loaded.sampleId < 0 || !loaded.hash) return fail('The take could not be decoded');

  let samplerId = -1;
  let created = false;
  if (target && target.moduleId >= 0 && target.type === 'sampler') {
    samplerId = target.moduleId;
  } else if (target) {
    samplerId = createSampler(module, target.worldX, target.worldY);
    created = samplerId >= 0;
  } else {
    const before = readJson<Array<{ id: number }>>(module, module._bespoke_get_modules_json(), []).length;
    samplerId = findOrCreateSampler(module);
    created = readJson<Array<{ id: number }>>(module, module._bespoke_get_modules_json(), []).length > before;
  }
  if (samplerId < 0 || !assignSampleToModule(module, samplerId, loaded.hash)) {
    return fail('No Sampler could take the sample');
  }

  let persisted = true;
  try {
    await deps.put(loaded.hash, buffer, sampleName);
  } catch (error) {
    persisted = false;
    console.warn('Take loaded into the Sampler but not saved to the sample store:', error);
  }
  return {
    ok: true,
    samplerId,
    created,
    persisted,
    hash: loaded.hash,
    message: `${sampleName} → ${created ? 'new ' : ''}Sampler${persisted ? '' : ' (not saved for later sessions)'}`,
  };
}

/**
 * Lets a take file dragged from the takes panel drop onto the canvas: onto a Sampler to load it
 * there, anywhere else to place a new Sampler holding it. Files from the desktop are left to the
 * sample drop target.
 */
export function installTakeDropTarget(
  canvas: HTMLCanvasElement,
  getModule: () => BespokeSynthModule | null,
  onStatus: (message: string, durationMs?: number) => void,
): () => void {
  const isTake = (event: DragEvent) => event.dataTransfer?.types.includes(TAKE_DRAG_TYPE) === true;
  const onDragOver = (event: DragEvent) => {
    if (!isTake(event)) return;
    event.preventDefault();
    if (event.dataTransfer) event.dataTransfer.dropEffect = 'copy';
    canvas.classList.add('sample-drop-active');
  };
  const onDragLeave = () => canvas.classList.remove('sample-drop-active');
  const onDrop = (event: DragEvent) => {
    if (!isTake(event)) return;
    event.preventDefault();
    // The sample drop target listens too; it only handles real files, but keep this one alone.
    event.stopImmediatePropagation();
    canvas.classList.remove('sample-drop-active');
    const module = getModule();
    const payload = parseTakeDragPayload(event.dataTransfer?.getData(TAKE_DRAG_TYPE) ?? '');
    if (!module || !payload) return;
    const target = takeDropTarget(module, event.offsetX, event.offsetY);
    if (!target) {
      onStatus('Drop the take on the canvas');
      return;
    }
    void loadTakeIntoSampler(module, payload.takeId, payload.file, payload.label, target)
      .then((result) => onStatus(result.message, result.ok ? undefined : 6000))
      .catch((error: unknown) => {
        console.error('Take drop failed', error);
        onStatus('Loading the take failed', 6000);
      });
  };
  // Capture phase: runs before the sample drop target's bubbling listener.
  canvas.addEventListener('dragover', onDragOver, true);
  canvas.addEventListener('dragleave', onDragLeave, true);
  canvas.addEventListener('drop', onDrop, true);
  return () => {
    canvas.removeEventListener('dragover', onDragOver, true);
    canvas.removeEventListener('dragleave', onDragLeave, true);
    canvas.removeEventListener('drop', onDrop, true);
  };
}
