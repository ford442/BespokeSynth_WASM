import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import type { RecordingSource } from '../audio/audioController';
import { createRecordRing } from '../audio/engineShared';
import { versionedAssetUrl } from '../app/assetUrl';
import type { LiveInstrument } from '../app/liveInstrument';
import { readJson } from '../app/wasmStrings';
import { setMidiInputObserver } from '../midi';
import { MainThreadBlockTap } from './blockTap';
import { MidiCapture, encodeMidiFile } from './midiFile';
import { TAKE_MIDI_FILE, TAKE_NAME_PATTERN, parseTakeJson, type TakeFileInfo, type TakeInfo } from './takeStore';

export type RecorderState = 'idle' | 'starting' | 'recording' | 'stopping';

/** A module armed for stem recording (bespoke_get_stem_armed_json). */
export interface ArmedStem {
  id: number;
  type: string;
  name: string;
}

/** The part of a Worker the recorder uses; tests pass a fake. */
export interface TakeWriterPort {
  postMessage(message: unknown, transfer?: Transferable[]): void;
  terminate(): void;
  onmessage: ((event: MessageEvent) => void) | null;
  onerror: ((event: ErrorEvent) => void) | null;
}

export interface TakeRecorderOptions {
  getModule(): BespokeSynthModule | null;
  /** Rec presses Play first; resolves once a backend runs (or failed). */
  play(): Promise<void>;
  recordingSource(): RecordingSource | null;
  live: LiveInstrument;
  notify(message: string, durationMs?: number): void;
  /** A take finished writing (the takes panel refreshes). */
  onTakeSaved?(take: TakeInfo): void;
  createWorker?(): TakeWriterPort;
  now?(): number;
}

interface WorkerReply {
  type: string;
  message?: string;
  frames?: number;
  take?: unknown;
}

interface ActiveTake {
  id: string;
  name: string;
  worker: TakeWriterPort;
  source: RecordingSource;
  stems: ArmedStem[];
  tap: MainThreadBlockTap | null;
  startedAt: number;
  midi: MidiCapture;
  bpm: number;
}

const OPEN_TIMEOUT_MS = 5000;
/** The writer only has the last few seconds left to write at Stop; past this something is wrong. */
const FINISH_TIMEOUT_MS = 30000;
const MONITOR_MS = 250;
const DISCARD_TIMEOUT_MS = 3000;

/** What renders a take's frames; a different one (or none) means the take lost its source. */
function sourceHandle(source: RecordingSource): object {
  return source.kind === 'engine' ? source.engine : source.player;
}

export function takeWriterUrl(): string {
  return versionedAssetUrl('audio/takeWriter.worker.js', window.location.href);
}

function pad(value: number): string {
  return String(value).padStart(2, '0');
}

/** "take-20261220-140305-a1b2": sorts by time, valid as an OPFS directory name. */
export function newTakeId(date = new Date(), random = Math.random()): string {
  const stamp = `${date.getFullYear()}${pad(date.getMonth() + 1)}${pad(date.getDate())}-${pad(date.getHours())}${pad(date.getMinutes())}${pad(date.getSeconds())}`;
  const suffix = Math.floor(random * 0x10000).toString(16).padStart(4, '0');
  return `take-${stamp}-${suffix}`;
}

export function takeDisplayName(date = new Date()): string {
  return `Take ${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())} ${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}`;
}

/** A stem's WAV: "stem-12-bass-synth.wav". */
export function stemFileName(stem: ArmedStem): string {
  const slug = stem.name
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+|-+$/g, '')
    .slice(0, 32);
  const name = `stem-${stem.id}${slug ? `-${slug}` : ''}.wav`;
  return TAKE_NAME_PATTERN.test(name) ? name : `stem-${stem.id}.wav`;
}

/** Asks the writer to delete the take it opened, then ends it (also when it does not answer). */
function discardTake(worker: TakeWriterPort): void {
  const timer = window.setTimeout(() => worker.terminate(), DISCARD_TIMEOUT_MS);
  worker.onmessage = (event: MessageEvent) => {
    const reply = (event.data ?? {}) as WorkerReply;
    if (reply.type !== 'aborted' && reply.type !== 'error') return;
    window.clearTimeout(timer);
    worker.terminate();
  };
  worker.onerror = null;
  worker.postMessage({ type: 'abort' });
}

export function formatTakeTime(seconds: number): string {
  const whole = Math.max(0, Math.floor(seconds));
  return `${Math.floor(whole / 60)}:${pad(whole % 60)}`;
}

/** The modules armed on the canvas, as the take will tap them (at most AudioGraphEngine::kMaxStemTaps). */
export function readArmedStems(module: BespokeSynthModule): ArmedStem[] {
  const raw = readJson<unknown>(module, module._bespoke_get_stem_armed_json(), []);
  if (!Array.isArray(raw)) return [];
  const stems: ArmedStem[] = [];
  const seen = new Set<number>();
  for (const entry of raw as unknown[]) {
    if (!entry || typeof entry !== 'object') continue;
    const item = entry as Record<string, unknown>;
    const id = item.id;
    if (typeof id !== 'number' || !Number.isInteger(id) || id < 0 || seen.has(id)) continue;
    seen.add(id);
    const type = typeof item.type === 'string' ? item.type : '';
    const name = typeof item.name === 'string' && item.name ? item.name : type || `module ${id}`;
    stems.push({ id, type, name });
  }
  return stems.slice(0, 8);
}

/**
 * Rec and Stop: records what the engine renders (master plus every armed stem) into a take in the
 * Origin Private File System, with the notes played alongside as a MIDI file.
 *
 * The audio never passes through the main thread when the AudioWorklet engine plays: its processor
 * writes frames into a SharedArrayBuffer ring that the take writer worker drains. With a main-thread
 * player (SAB ring or message port) the graph already renders here, so each block is batched and
 * posted to the same worker. Either way the take is the rendered signal, not a re-capture of the
 * speakers, so an underrun on the way out does not reach the file.
 */
export class TakeRecorder {
  private readonly options: TakeRecorderOptions;
  private readonly now: () => number;
  private stateValue: RecorderState = 'idle';
  private active: ActiveTake | null = null;
  private monitor: number | null = null;
  private readonly listeners = new Set<() => void>();
  private replyWaiter: ((reply: WorkerReply) => boolean) | null = null;
  private lastTake: TakeInfo | null = null;
  private lastError: string | null = null;

  constructor(options: TakeRecorderOptions) {
    this.options = options;
    this.now = options.now ?? (() => performance.now());
  }

  get state(): RecorderState {
    return this.stateValue;
  }

  /** Seconds since the take started (0 when not recording). */
  elapsedSeconds(): number {
    return this.active && this.stateValue === 'recording' ? (this.now() - this.active.startedAt) / 1000 : 0;
  }

  /** The take being written, if any (its files are locked until it finishes). */
  activeTakeId(): string | null {
    return this.active?.id ?? null;
  }

  lastSavedTake(): TakeInfo | null {
    return this.lastTake;
  }

  lastErrorMessage(): string | null {
    return this.lastError;
  }

  armedStemCount(): number {
    const module = this.options.getModule();
    return module ? readArmedStems(module).length : 0;
  }

  onChange(listener: () => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  toggle(): Promise<unknown> {
    return this.stateValue === 'idle' ? this.start() : this.stop();
  }

  /** Starts Play and a take. Resolves true once frames flow to the writer. */
  async start(): Promise<boolean> {
    if (this.stateValue !== 'idle') return false;
    this.lastError = null;
    this.setState('starting');
    try {
      await this.options.play();
      const module = this.options.getModule();
      const source = this.options.recordingSource();
      if (!module || !source) {
        throw new Error('Recording needs an AudioWorklet audio backend (this browser is using SDL2 audio)');
      }
      await this.open(module, source);
      return true;
    } catch (error) {
      this.fail(error instanceof Error ? error.message : String(error));
      return false;
    }
  }

  /** Ends the take; resolves with what was saved (null if nothing was). */
  async stop(): Promise<TakeInfo | null> {
    const take = this.active;
    if (this.stateValue !== 'recording' || !take) return null;
    this.setState('stopping');
    this.stopMonitor();
    const endedAt = this.now();
    const tracks = take.midi.stop(endedAt);
    this.detachMidi();

    let frames: number | undefined;
    if (take.source.kind === 'engine') {
      const result = await take.source.engine.stopRecording();
      frames = result ? result.frames : undefined;
    } else {
      take.source.player.setBlockTap(null);
      take.tap?.flush();
      frames = take.tap?.frames;
      if (take.stems.length > 0) this.options.getModule()?._bespoke_set_stem_taps(0, 0);
    }
    this.options.getModule()?._bespoke_set_recording_active(0);

    let midiNotes = 0;
    if (tracks.length > 0) {
      const bytes = encodeMidiFile(tracks, { bpm: take.bpm, name: take.name });
      for (const track of tracks) {
        midiNotes += track.events.filter((event) => (event.bytes[0] & 0xf0) === 0x90 && event.bytes[2] > 0).length;
      }
      take.worker.postMessage({ type: 'file', name: TAKE_MIDI_FILE, bytes: bytes.buffer }, [bytes.buffer]);
    }

    const done = this.waitFor(take.worker, (reply) => reply.type === 'done', FINISH_TIMEOUT_MS);
    take.worker.postMessage({ type: 'finish', frames, meta: { midiNotes } });
    try {
      const reply = await done;
      const saved = parseTakeJson(JSON.stringify(reply.take ?? null), take.id);
      take.worker.terminate();
      this.active = null;
      this.setState('idle');
      if (saved) {
        this.lastTake = saved;
        const dropped = saved.droppedFrames > 0 ? ` (${Math.round((saved.droppedFrames / saved.sampleRate) * 1000)} ms lost)` : '';
        this.options.notify(`Saved ${saved.name}: ${formatTakeTime(saved.seconds)}${dropped}`, 4000);
        this.options.onTakeSaved?.(saved);
      }
      return saved;
    } catch (error) {
      this.fail(error instanceof Error ? error.message : String(error));
      return null;
    }
  }

  dispose(): void {
    if (this.active) void this.stop();
  }

  // ---- internals ------------------------------------------------------------------------------

  private async open(module: BespokeSynthModule, source: RecordingSource): Promise<void> {
    const stems = readArmedStems(module);
    const date = new Date();
    const id = newTakeId(date);
    const name = takeDisplayName(date);
    const width = 2 + stems.length * 2;
    const files: TakeFileInfo[] = [
      { file: 'master.wav', kind: 'master', label: 'Master' },
      ...stems.map((stem): TakeFileInfo => ({ file: stemFileName(stem), kind: 'stem', label: stem.name, moduleId: stem.id })),
    ];
    const bpm = module._bespoke_get_tempo();
    const ring = source.kind === 'engine' ? createRecordRing(width, source.sampleRate) : null;

    const worker = this.options.createWorker?.() ?? (new Worker(takeWriterUrl()) as TakeWriterPort);
    worker.onmessage = (event: MessageEvent) => this.onWorkerMessage(worker, (event.data ?? {}) as WorkerReply);
    worker.onerror = (event: ErrorEvent) => {
      event.preventDefault();
      this.onWorkerMessage(worker, { type: 'error', message: event.message || 'the take writer failed' });
    };
    const take: ActiveTake = {
      id,
      name,
      worker,
      source,
      stems,
      tap: null,
      startedAt: 0,
      midi: new MidiCapture(this.now),
      bpm,
    };
    this.active = take;

    const opened = this.waitFor(worker, (reply) => reply.type === 'opened', OPEN_TIMEOUT_MS);
    worker.postMessage({
      type: 'open',
      takeId: id,
      sampleRate: Math.round(source.sampleRate),
      width,
      files: files.map((file) => ({ name: file.file })),
      ring: ring?.sab,
      meta: {
        name,
        createdAt: date.getTime(),
        backend: source.kind === 'engine' ? 'worklet' : 'main-thread',
        bpm,
        files,
      },
    });
    await opened;

    if (source.kind === 'engine' && ring) {
      await source.engine.startRecording(ring.sab, stems.map((stem) => stem.id));
    } else if (source.kind === 'main') {
      if (stems.length > 0) {
        const ptr = module._malloc(stems.length * 4);
        if (!ptr) throw new Error('WASM heap exhausted');
        new Int32Array(module.HEAPU8.buffer, ptr, stems.length).set(stems.map((stem) => stem.id));
        const tapped = module._bespoke_set_stem_taps(ptr, stems.length);
        module._free(ptr);
        if (tapped !== stems.length) {
          module._bespoke_set_stem_taps(0, 0);
          throw new Error('the engine could not tap every armed stem');
        }
      }
      take.tap = new MainThreadBlockTap(
        { postChunk: (samples) => worker.postMessage({ type: 'chunk', samples }, [samples.buffer]) },
        stems.length,
      );
      source.player.setBlockTap(take.tap);
    }

    take.startedAt = this.now();
    take.midi.start(take.startedAt);
    this.attachMidi(take.midi);
    module._bespoke_set_recording_active(1);
    this.setState('recording');
    this.startMonitor();
  }

  private attachMidi(capture: MidiCapture): void {
    this.options.live.setPerformanceListener((bytes, atMs) => capture.add('performance', bytes, atMs));
    setMidiInputObserver((data, atMs) => capture.add('performance', data, atMs));
    this.options.live.graphNotes.setCaptureListener((bytes, atMs) => capture.add('graph', bytes, atMs));
  }

  private detachMidi(): void {
    this.options.live.setPerformanceListener(null);
    setMidiInputObserver(null);
    this.options.live.graphNotes.setCaptureListener(null);
  }

  private waitFor(worker: TakeWriterPort, match: (reply: WorkerReply) => boolean, timeoutMs: number): Promise<WorkerReply> {
    return new Promise<WorkerReply>((resolve, reject) => {
      const timer = window.setTimeout(() => {
        if (this.replyWaiter === waiter) this.replyWaiter = null;
        reject(new Error('the take writer did not answer'));
      }, timeoutMs);
      const waiter = (reply: WorkerReply): boolean => {
        if (reply.type === 'error') {
          window.clearTimeout(timer);
          reject(new Error(reply.message ?? 'the take writer failed'));
          return true;
        }
        if (!match(reply)) return false;
        window.clearTimeout(timer);
        resolve(reply);
        return true;
      };
      if (this.active?.worker === worker) this.replyWaiter = waiter;
    });
  }

  private onWorkerMessage(worker: TakeWriterPort, reply: WorkerReply): void {
    if (this.active?.worker !== worker) return;
    const waiter = this.replyWaiter;
    if (waiter?.(reply)) {
      if (this.replyWaiter === waiter) this.replyWaiter = null;
      return;
    }
    if (reply.type === 'error') this.fail(reply.message ?? 'the take writer failed');
    else if (reply.type === 'limit' && this.stateValue === 'recording') {
      this.options.notify('The take reached the 4 GB WAV limit and was stopped', 6000);
      void this.stop();
    }
  }

  /**
   * Ends whatever is in flight: taps off, writer gone. A take that never started recording is
   * deleted; one that failed mid-way keeps its files (listed as incomplete, up to the last second).
   */
  private fail(message: string): void {
    const started = this.stateValue === 'recording' || this.stateValue === 'stopping';
    this.lastError = message;
    this.stopMonitor();
    this.detachMidi();
    const take = this.active;
    this.active = null;
    this.replyWaiter = null;
    const module = this.options.getModule();
    if (take) {
      if (take.source.kind === 'engine') void take.source.engine.stopRecording();
      else take.source.player.setBlockTap(null);
      if (take.stems.length > 0 && take.source.kind === 'main') module?._bespoke_set_stem_taps(0, 0);
      if (started) take.worker.terminate();
      else discardTake(take.worker);
    }
    module?._bespoke_set_recording_active(0);
    console.warn('Recording failed:', message);
    this.options.notify(`Recording failed: ${message}`, 6000);
    this.setState('idle');
  }

  /** Ends the take when its source goes away (the engine died, the player stopped). */
  private startMonitor(): void {
    this.stopMonitor();
    this.monitor = window.setInterval(() => {
      const take = this.active;
      if (!take || this.stateValue !== 'recording') return;
      const current = this.options.recordingSource();
      if (!current || sourceHandle(current) !== sourceHandle(take.source)) {
        void this.stop();
        return;
      }
      this.emit();
    }, MONITOR_MS);
  }

  private stopMonitor(): void {
    if (this.monitor !== null) window.clearInterval(this.monitor);
    this.monitor = null;
  }

  private setState(state: RecorderState): void {
    this.stateValue = state;
    this.emit();
  }

  private emit(): void {
    this.listeners.forEach((listener) => listener());
  }
}
