import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  resolveAudioBackendChoice,
  type AudioBackendChoice,
  type AudioBackendId,
} from './audioMode';
import {
  canUseWorkletRingBackend,
  createWorkletRingBackend,
  type WorkletRingBackend,
  type WorkletRingStats,
} from './workletRingBackend';
import { canUseWorkletPortBackend, createWorkletPortBackend } from './workletPortBackend';
import {
  AUDIO_BACKEND_WORKLET_WASM,
  compileWorkletEngine,
  createWorkletEngineBackend,
  type WorkletEngineBackend,
} from './workletEngineBackend';
import { AUDIO_BACKEND_PORT, readAudioHealth, type AudioHealth } from './audioHealth';
import { AudioStatusMonitor, type AudioContextStateLike, type AudioStatus } from './audioStatus';
import { startInputCapture, type InputCaptureHandle } from './inputCapture';
import { sharedAudioContext } from './sharedAudioContext';
import { MicController } from './micController';
import type { LiveInstrument } from '../app/liveInstrument';

export interface AudioControllerOptions {
  getModule: () => BespokeSynthModule | null;
  /** A user-visible status line (toast). */
  notify: (message: string, durationMs?: number) => void;
  live: LiveInstrument;
}

/**
 * Where a take's audio comes from (src/recording/takeRecorder.ts): the AudioWorklet engine writes
 * frames into a record ring itself; a main-thread player hands each block it renders to a tap.
 */
export type RecordingSource =
  | { kind: 'engine'; sampleRate: number; engine: WorkletEngineBackend }
  | { kind: 'main'; sampleRate: number; player: WorkletRingBackend };

const BACKEND_IDS: Record<AudioBackendId, number> = {
  worklet: AUDIO_BACKEND_WORKLET_WASM,
  ring: 1,
  sdl: 0,
  port: AUDIO_BACKEND_PORT,
};

/**
 * Everything between the Play button and the speakers: choosing and starting a backend (worklet
 * engine, SAB ring, message port, SDL2 as the last resort), keeping Play working across browser
 * autoplay rules, reporting health and the real output state, and the microphone.
 */
export class AudioController {
  readonly choice: AudioBackendChoice = resolveAudioBackendChoice();
  backendId: AudioBackendId = this.choice.backend;
  /** What the browser says about the output: AudioContext state, clock, device list (audioStatus.ts). */
  readonly status: AudioStatusMonitor;
  readonly mic: MicController;

  private readonly options: AudioControllerOptions;
  /** The main-thread-DSP AudioWorklet player: the SAB ring, or the message-port player without isolation. */
  private workletRing: WorkletRingBackend | null = null;
  /** Option A: the graph runs in a DSP-only WASM instance inside the AudioWorklet. */
  private workletEngine: WorkletEngineBackend | null = null;
  private workletEngineStarting: Promise<boolean> | null = null;
  private workletEngineError: string | null = null;
  /** In-flight Play: a second click while the backend starts joins it instead of opening another context. */
  private playbackStarting: Promise<void> | null = null;
  private playRequested = false;

  constructor(options: AudioControllerOptions) {
    this.options = options;
    this.status = new AudioStatusMonitor({
      getBackend: () => this.backendId,
      getContext: () => this.currentContext(),
      getPlayRequested: () => this.playRequested,
    });
    this.mic = new MicController({
      start: () => this.startMicCapture(),
      notify: (message, durationMs) => this.options.notify(message, durationMs),
    });
  }

  private get module(): BespokeSynthModule | null {
    return this.options.getModule();
  }

  // ---- state ---------------------------------------------------------------------------------

  /** The AudioContext that plays now (SDL2 keeps its own); null before Play. */
  currentContext(): AudioContext | null {
    return (
      this.workletEngine?.getContext() ??
      this.workletRing?.getContext() ??
      this.module?.bespokeGetSdlAudioContext?.() ??
      sharedAudioContext.peek()
    );
  }

  getStatus(): AudioStatus {
    return this.status.poll();
  }

  getRingStats(): WorkletRingStats | null {
    return this.workletEngine?.getStats() ?? this.workletRing?.getStats() ?? null;
  }

  /**
   * The playing engine's health: the worklet engine's while it plays (heapBytes and
   * mainThreadBlocks still describe the UI module), else the UI module's own.
   */
  getHealth(): AudioHealth | null {
    const main = readAudioHealth(this.module);
    const engine = this.workletEngine?.getHealth();
    if (!engine) {
      return main && this.workletEngineError ? { ...main, engineError: this.workletEngineError } : main;
    }
    return {
      ...engine,
      heapBytes: main?.heapBytes,
      mainThreadBlocks: main?.callbackCount ?? 0,
      noteMarginMs: this.options.live.noteClock.getMarginMs(),
    };
  }

  /** The worklet engine while it plays, for components that talk to it (the script panel). */
  runningEngine(): WorkletEngineBackend | null {
    return this.workletEngine?.isRunning() ? this.workletEngine : null;
  }

  /** What plays the graph now, if a take can record from it; null before Play and on SDL2. */
  recordingSource(): RecordingSource | null {
    const engine = this.runningEngine();
    const engineContext = engine?.getContext();
    if (engine && engineContext) return { kind: 'engine', sampleRate: engineContext.sampleRate, engine };
    const player = this.workletRing;
    const playerContext = player?.getContext();
    if (player?.isRunning() && playerContext) return { kind: 'main', sampleRate: playerContext.sampleRate, player };
    return null;
  }

  /** Mirrors the worklet engine's beat, meters and scope samples into the UI module now. */
  syncEngine(): void {
    if (!this.workletEngine) return;
    this.workletEngine.syncToMain();
    this.options.live.noteClock.observeLateNotes(this.workletEngine.lateNoteCount());
  }

  /** Audio queued ahead of the speakers; 0 when SDL plays (its buffer is a few ms). */
  queuedAudioMs(): number {
    // The worklet engine renders one quantum ahead; only the device latency remains.
    if (this.workletEngine?.isRunning()) return this.workletEngine.outputLatencySeconds() * 1000;
    const ring = this.workletRing;
    const context = ring?.getContext();
    const stats = ring?.getStats();
    if (!ring || !ring.isRunning() || !context || !stats) return 0;
    return (stats.depthFrames / context.sampleRate) * 1000;
  }

  // ---- startup -------------------------------------------------------------------------------

  /** Tells the UI module which backend will play, and logs/announces the choice. */
  announceBackend(): void {
    const module = this.module;
    if (!module) return;
    module._bespoke_set_audio_backend_id(BACKEND_IDS[this.backendId]);
    const choice = this.choice;
    if (choice.backend === 'worklet') {
      console.log(`Audio backend: worklet engine (${choice.source}) — starts on Play`);
      // Compile the engine's .wasm while the user looks at the canvas; Play then only instantiates.
      compileWorkletEngine().catch(() => undefined);
    } else if (choice.backend === 'ring') {
      console.log(`Audio backend: worklet ring, main-thread DSP (${choice.source}) — starts on Play`);
    } else if (choice.backend === 'port') {
      const why = choice.fallbackReason ? `; shared-memory backends unavailable: ${choice.fallbackReason}` : '';
      console.log(`Audio backend: AudioWorklet message port, main-thread DSP (${choice.source}) — starts on Play${why}`);
    } else if (choice.fallbackReason) {
      const message = `Audio: SDL2 fallback — AudioWorklet unavailable: ${choice.fallbackReason}`;
      console.warn(message);
      this.options.notify(message, 8000);
    } else {
      console.log(`Audio backend: SDL2 (${choice.source})`);
    }
  }

  // ---- play / stop ---------------------------------------------------------------------------

  /** Never rejects: every failure ends in SDL playback (or a status message). */
  play(): Promise<void> {
    this.playRequested = true;
    // Inside the click: a context the browser suspended (autoplay policy, a tab put to sleep, a
    // device change) only resumes from a user gesture, and Play must not depend on the engine
    // having just been created. Without this, "running" engines stayed silent after a suspend.
    this.resumeContext();
    if (!this.playbackStarting) {
      this.playbackStarting = this.startPlaybackOnce()
        .catch((error: unknown) => {
          console.error('Playback failed to start:', error);
          this.status.noteStartError(error instanceof Error ? error.message : String(error));
          this.options.notify('Audio failed to start');
        })
        .finally(() => {
          this.playbackStarting = null;
        });
    }
    return this.playbackStarting;
  }

  stop(): void {
    const module = this.module;
    if (!module) return;
    this.playRequested = false;
    module._bespoke_stop();
    this.workletRing?.stop();
  }

  /** Resumes whichever AudioContext plays now when it is not running. Safe to call on every Play. */
  resumeContext(): void {
    const context = this.currentContext();
    if (!context) return;
    const state = context.state as AudioContextStateLike;
    if (state === 'running' || state === 'closed') return;
    context.resume().catch((error: unknown) => {
      console.warn('AudioContext.resume() failed:', error);
      this.status.noteStartError(`the browser would not resume audio (${error instanceof Error ? error.message : String(error)})`);
    });
  }

  private async startPlaybackOnce(): Promise<void> {
    const module = this.module;
    if (!module) return;
    this.status.noteStartError(null);

    if (this.backendId === 'worklet' && (await this.ensureWorkletEngine())) {
      this.playIfStillRequested();
      return;
    }

    // Main-thread-DSP AudioWorklet players, best first: the SAB ring, then the message-port
    // player, which needs no cross-origin isolation. SDL2 comes after both.
    const players: Array<'ring' | 'port'> =
      this.backendId === 'worklet' || this.backendId === 'ring'
        ? ['ring', 'port']
        : this.backendId === 'port'
          ? ['port']
          : [];
    for (const kind of players) {
      if (await this.startWorkletPlayer(kind)) return;
    }

    // Last resort: Emscripten's SDL2 driver (a deprecated ScriptProcessorNode). Nothing opens it at load.
    this.backendId = 'sdl';
    if (players.length > 0) {
      const message = 'Audio: AudioWorklet players failed; using SDL2';
      console.warn(message);
      this.options.notify(message, 8000);
    }
    if (module._bespoke_enable_sdl_audio() !== 1) {
      const message = 'Audio output could not be opened';
      this.status.noteStartError(message);
      this.options.notify(message, 8000);
      return;
    }
    // SDL2 created its AudioContext just now, inside the Play click, so it may start running; if the
    // browser still holds it, resuming here is as close to the gesture as this code gets.
    const sdlContext = module.bespokeGetSdlAudioContext?.();
    if (sdlContext?.state === 'suspended') await sdlContext.resume().catch(() => undefined);
    module._bespoke_set_external_audio(0);
    module._bespoke_set_audio_backend_id(0);
    this.playIfStillRequested();
  }

  /** Starts the ring or message-port player; on failure it rolls itself back, steps down a backend and returns false. */
  private async startWorkletPlayer(kind: 'ring' | 'port'): Promise<boolean> {
    const module = this.module;
    if (!module) return false;
    const stepDown: AudioBackendId = kind === 'ring' ? 'port' : 'sdl';
    const gate = kind === 'ring' ? canUseWorkletRingBackend() : canUseWorkletPortBackend();
    if (!gate.ok) {
      console.warn(`Audio: ${kind} AudioWorklet player unavailable:`, gate.reason);
      this.backendId = stepDown;
      return false;
    }
    let player = this.workletRing;
    if (!player) {
      player = (kind === 'ring' ? createWorkletRingBackend : createWorkletPortBackend)(module);
      player.setProcessorErrorHandler((message) => this.onProcessorError('player', message));
      this.workletRing = player;
    }
    try {
      await player.start();
      this.backendId = kind;
      this.playIfStillRequested();
      return true;
    } catch (error) {
      // start() rolled itself back (external audio off, context closed).
      const reason = error instanceof Error ? error.message : String(error);
      player.dispose();
      if (this.workletRing === player) this.workletRing = null;
      this.backendId = stepDown;
      const message = `Audio: ${kind} AudioWorklet player failed (${reason}); falling back`;
      console.warn(message);
      this.options.notify(message, 8000);
      return false;
    }
  }

  /** Stop pressed while the backend was starting wins. */
  private playIfStillRequested(): void {
    if (!this.playRequested) {
      this.workletRing?.stop();
      return;
    }
    this.module?._bespoke_play();
    this.resumeContext();
  }

  /**
   * Starts the worklet engine once. On failure (no engine build, ABI mismatch, worklet error)
   * the app falls back to the main-thread SAB ring for the rest of the session.
   */
  ensureWorkletEngine(): Promise<boolean> {
    if (this.workletEngine?.isRunning()) return Promise.resolve(true);
    const module = this.module;
    if (!module || this.backendId !== 'worklet') return Promise.resolve(false);
    if (!this.workletEngineStarting) {
      const engine = createWorkletEngineBackend(module);
      engine.setProcessorErrorHandler((message) => this.onProcessorError('engine', message));
      this.workletEngineStarting = engine.start().then(
        () => {
          this.workletEngine = engine;
          this.workletEngineError = null;
          this.options.live.graphNotes.setSource(engine.graphNotes);
          this.options.live.clipRecords.setSource(engine.clipRecords);
          console.log('Audio backend: worklet engine (graph runs in the AudioWorklet)');
          return true;
        },
        (error: unknown) => {
          engine.dispose();
          this.workletEngineError = error instanceof Error ? error.message : String(error);
          this.backendId = 'ring';
          const message = `Audio: worklet engine unavailable (${this.workletEngineError}); using the main-thread ring`;
          console.warn(message);
          this.options.notify(message, 8000);
          return false;
        },
      );
      void this.workletEngineStarting.finally(() => {
        this.workletEngineStarting = null;
      });
    }
    return this.workletEngineStarting;
  }

  /**
   * A worklet processor threw. Its node is dead for good (it outputs silence), so say so in the
   * status chip and drop the backend: the next Play builds a fresh one.
   */
  private onProcessorError(source: 'engine' | 'player', message: string): void {
    console.error(`Audio processor error (${source}): ${message}`);
    this.status.noteProcessorError(message);
    this.options.notify(`Audio stopped: ${message}. Press Play to restart.`, 8000);
    // Leave the error callback before tearing the node down.
    window.setTimeout(() => {
      if (source === 'engine') {
        this.options.live.graphNotes.setSource(null);
        this.options.live.clipRecords.setSource(null);
        this.workletEngine?.dispose();
        this.workletEngine = null;
      } else {
        this.workletRing?.dispose();
        this.workletRing = null;
      }
    }, 0);
  }

  // ---- microphone ----------------------------------------------------------------------------

  toggleMic(): Promise<void> {
    return this.mic.toggle();
  }

  private async startMicCapture(): Promise<InputCaptureHandle> {
    const module = this.module;
    if (!module) throw new Error('The audio engine is not ready yet');
    // The mic feeds whichever instance plays the graph, so settle that first.
    const engine = (await this.ensureWorkletEngine()) ? this.workletEngine : null;
    const ring = engine?.getInputRing();
    return startInputCapture(
      module,
      engine && ring
        ? { ring, setActive: (active) => engine.setInputActive(active), context: engine.getContext() }
        : { context: this.workletRing?.getContext() ?? sharedAudioContext.peek() },
    );
  }

  // ---- teardown ------------------------------------------------------------------------------

  dispose(): void {
    this.status.dispose();
    this.mic.dispose();
    this.options.live.graphNotes.setSource(null);
    this.options.live.clipRecords.setSource(null);
    this.workletEngine?.dispose();
    this.workletEngine = null;
    this.workletRing?.dispose();
    this.workletRing = null;
    // After the backends: the one context every backend and the microphone shared.
    void sharedAudioContext.close();
  }
}
