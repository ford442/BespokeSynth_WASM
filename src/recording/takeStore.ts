/**
 * Takes in the Origin Private File System: one directory per take under `bespokesynth-takes/`,
 * holding `take.json`, `master.wav`, one `stem-*.wav` per armed module and `take.mid` when notes
 * were played (src/audio/processors/takeWriter.worker.js writes them). Everything here only reads
 * or deletes; names are validated before they reach a handle, so a crafted take.json cannot point
 * outside its directory.
 */

export const TAKES_DIR = 'bespokesynth-takes';
/** Same rule as the writer: one path segment, no dots first, no separators. */
export const TAKE_NAME_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._-]{0,95}$/;
/** RIFF + fmt (IEEE float) + fact + data, as the writer lays it out. */
export const TAKE_WAV_HEADER_BYTES = 58;
export const TAKE_MIDI_FILE = 'take.mid';
/** What a drag of a take file carries (JSON: { takeId, file, label }). */
export const TAKE_DRAG_TYPE = 'application/x-bespoke-take';

export type TakeFileKind = 'master' | 'stem';

export interface TakeFileInfo {
  file: string;
  kind: TakeFileKind;
  label: string;
  moduleId?: number;
  bytes?: number;
}

export interface TakeInfo {
  id: string;
  name: string;
  /** Milliseconds since the epoch. */
  createdAt: number;
  sampleRate: number;
  frames: number;
  seconds: number;
  /** Frames the writer could not keep up with (the AudioWorklet dropped whole quanta). */
  droppedFrames: number;
  /** False when the tab closed mid-take: the WAVs hold everything up to the last header update. */
  complete: boolean;
  backend: string;
  bpm: number;
  files: TakeFileInfo[];
  extraFiles: string[];
  midiNotes: number;
}

export interface TakeDragPayload {
  takeId: string;
  file: string;
  label: string;
}

function finiteOr(value: unknown, fallback: number): number {
  return typeof value === 'number' && Number.isFinite(value) ? value : fallback;
}

/** Validates a take.json; null when it is not a take this app wrote. */
export function parseTakeJson(text: string, dirName: string): TakeInfo | null {
  let raw: unknown;
  try {
    raw = JSON.parse(text);
  } catch {
    return null;
  }
  if (!raw || typeof raw !== 'object') return null;
  const take = raw as Record<string, unknown>;
  if (take.id !== dirName || !TAKE_NAME_PATTERN.test(dirName)) return null;
  const files: TakeFileInfo[] = [];
  if (Array.isArray(take.files)) {
    for (const entry of take.files as unknown[]) {
      if (!entry || typeof entry !== 'object') continue;
      const file = entry as Record<string, unknown>;
      if (typeof file.file !== 'string' || !TAKE_NAME_PATTERN.test(file.file) || !file.file.endsWith('.wav')) continue;
      const kind: TakeFileKind = file.kind === 'stem' ? 'stem' : 'master';
      files.push({
        file: file.file,
        kind,
        label: typeof file.label === 'string' ? file.label.slice(0, 80) : file.file,
        moduleId: typeof file.moduleId === 'number' ? file.moduleId : undefined,
        bytes: typeof file.bytes === 'number' ? file.bytes : undefined,
      });
    }
  }
  if (files.length === 0) return null;
  const extraFiles = Array.isArray(take.extraFiles)
    ? (take.extraFiles as unknown[]).filter((name): name is string => typeof name === 'string' && TAKE_NAME_PATTERN.test(name))
    : [];
  const sampleRate = finiteOr(take.sampleRate, 0);
  const frames = Math.max(0, finiteOr(take.frames, 0));
  return {
    id: dirName,
    name: typeof take.name === 'string' && take.name ? take.name.slice(0, 80) : dirName,
    createdAt: finiteOr(take.createdAt, 0),
    sampleRate,
    frames,
    seconds: sampleRate > 0 ? frames / sampleRate : 0,
    droppedFrames: Math.max(0, finiteOr(take.droppedFrames, 0)),
    complete: take.complete === true,
    backend: typeof take.backend === 'string' ? take.backend : '',
    bpm: finiteOr(take.bpm, 120),
    files,
    extraFiles,
    midiNotes: Math.max(0, finiteOr(take.midiNotes, 0)),
  };
}

/** FileSystemDirectoryHandle's async iterator (lib "DOM.AsyncIterable" is not in this build's tsconfig). */
type IterableDirectory = FileSystemDirectoryHandle & { entries(): AsyncIterableIterator<[string, FileSystemHandle]> };

async function takesRoot(create: boolean): Promise<FileSystemDirectoryHandle | null> {
  // Older browsers (and insecure origins) have no storage manager or no OPFS.
  const storage = (typeof navigator === 'undefined' ? undefined : navigator.storage) as StorageManager | undefined;
  if (typeof storage?.getDirectory !== 'function') return null;
  try {
    const root = await navigator.storage.getDirectory();
    return await root.getDirectoryHandle(TAKES_DIR, { create });
  } catch {
    return null;
  }
}

async function readTakeDir(dir: FileSystemDirectoryHandle, name: string): Promise<TakeInfo | null> {
  try {
    const jsonFile = await (await dir.getFileHandle('take.json')).getFile();
    const take = parseTakeJson(await jsonFile.text(), name);
    if (!take || take.complete || take.sampleRate <= 0) return take;
    // The tab closed mid-take: the master's header was kept current, so its size says how long it is.
    const master = await (await dir.getFileHandle(take.files[0].file)).getFile();
    const frames = Math.max(0, Math.floor((master.size - TAKE_WAV_HEADER_BYTES) / 8));
    return { ...take, frames, seconds: frames / take.sampleRate };
  } catch {
    return null;
  }
}

/** Every readable take, newest first. `skip` (the take being written) is left out: its files are locked. */
export async function listTakes(skip?: string | null): Promise<TakeInfo[]> {
  const root = await takesRoot(false);
  if (!root) return [];
  const takes: TakeInfo[] = [];
  for await (const [name, handle] of (root as IterableDirectory).entries()) {
    if (handle.kind !== 'directory' || name === skip || !TAKE_NAME_PATTERN.test(name)) continue;
    const take = await readTakeDir(handle as FileSystemDirectoryHandle, name);
    if (take) takes.push(take);
  }
  takes.sort((a, b) => b.createdAt - a.createdAt || b.id.localeCompare(a.id));
  return takes;
}

export async function readTakeInfo(takeId: string): Promise<TakeInfo | null> {
  if (!TAKE_NAME_PATTERN.test(takeId)) return null;
  const root = await takesRoot(false);
  if (!root) return null;
  try {
    return await readTakeDir(await root.getDirectoryHandle(takeId), takeId);
  } catch {
    return null;
  }
}

/** One file of a take (a WAV or take.mid), or null. */
export async function readTakeFile(takeId: string, file: string): Promise<File | null> {
  if (!TAKE_NAME_PATTERN.test(takeId) || !TAKE_NAME_PATTERN.test(file)) return null;
  const root = await takesRoot(false);
  if (!root) return null;
  try {
    const dir = await root.getDirectoryHandle(takeId);
    return await (await dir.getFileHandle(file)).getFile();
  } catch {
    return null;
  }
}

export async function deleteTake(takeId: string): Promise<boolean> {
  if (!TAKE_NAME_PATTERN.test(takeId)) return false;
  const root = await takesRoot(false);
  if (!root) return false;
  try {
    await root.removeEntry(takeId, { recursive: true });
    return true;
  } catch {
    return false;
  }
}

/** The name a downloaded file gets: "<take name> - <label>.wav". */
export function takeDownloadName(take: Pick<TakeInfo, 'name'>, label: string, extension: string): string {
  const clean = (text: string) => text.replace(/[\\/:*?"<>|]+/g, '-').replace(/\s+/g, ' ').trim();
  return `${clean(take.name)} - ${clean(label)}.${extension}`;
}

export function parseTakeDragPayload(text: string): TakeDragPayload | null {
  try {
    const raw = JSON.parse(text) as Partial<TakeDragPayload>;
    if (typeof raw.takeId !== 'string' || typeof raw.file !== 'string') return null;
    if (!TAKE_NAME_PATTERN.test(raw.takeId) || !TAKE_NAME_PATTERN.test(raw.file)) return null;
    return { takeId: raw.takeId, file: raw.file, label: typeof raw.label === 'string' ? raw.label : raw.file };
  } catch {
    return null;
  }
}
