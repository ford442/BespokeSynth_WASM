/**
 * Default AudioWorklet path (Option A, docs/wasm-audio.md): a second, DSP-only WASM
 * instance (BespokeSynthWASM_audio) runs the graph inside the AudioWorklet, so a long
 * canvas frame cannot starve the speakers. The UI module keeps editing the patch;
 * every published snapshot is encoded and posted to the worklet, and performance and
 * script notes go through a SharedArrayBuffer ring the worklet drains each quantum.
 * Telemetry (beat, peaks, scope samples, graph notes for MIDI out, health) comes back
 * through shared memory and is mirrored into the UI module once per frame.
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import type { ClipRecordSource } from '../app/clipRecording';
import type { GraphNoteSource } from '../app/graphMidiOut';
import type { AudioHealth } from './audioHealth';
import { wasmMalloc } from '../app/wasmStrings';
import { versionedAssetUrl } from '../app/assetUrl';
import { workletSupport } from './audioMode';
import { sharedAudioContext } from './sharedAudioContext';
import {
  ANALYSIS_RING_FRAMES,
  BLOCK_TIME_BUCKETS,
  CLOCK_CLOSED,
  EVENT_RING_WORDS,
  INPUT_RING_WORDS,
  CLIP_RECORD_WORDS,
  CLIP_RING_WORDS,
  MIDI_OUT_RING_WORDS,
  MIDI_OUT_WORDS,
  RING_DROPPED,
  SLOT_BEAT,
  SLOT_BLOCK_TIME_HISTOGRAM,
  SLOT_CALLBACK_COUNT,
  SLOT_CPU_LOAD,
  SLOT_DIRECT_SCRIPT_NOTES,
  SLOT_ENGINE_SCOPE,
  SLOT_HEAP_BYTES,
  SLOT_LAST_INTERVAL_MS,
  SLOT_LAST_PROCESS_MS,
  SLOT_LATE_NOTES,
  SLOT_MAX_PROCESS_MS,
  SLOT_NOTE_DROP_COUNT,
  SLOT_RT_ALLOCATIONS,
  SLOT_RT_COUNTS_ALLOCATIONS,
  SLOT_RT_FREES,
  SLOT_RT_LOCKS,
  SLOT_SNAPSHOT_COUNT,
  SLOT_SPLIT_BLOCKS,
  SLOT_TIMED_NOTES,
  SLOT_UNDERRUN_COUNT,
  ST_INPUT_ACTIVE,
  ST_MIDI_CAPTURE,
  ST_PEAK_INPUT,
  ST_PEAK_L,
  ST_PEAK_R,
  ST_READY,
  createAnalysisRing,
  createSabRing,
  createScriptChannel,
  createStatusBlock,
  createTapShare,
  MAX_SIGNAL_WATCHES,
  readAnalysisRing,
  ringDrainWords,
  EventRingWriter,
  takePeak,
  type AnalysisRing,
  type SabRing,
  type ScriptEngineLink,
  type StatusBlock,
  type TapShare,
} from './engineShared';
import type { WorkletRingStats } from './workletRingBackend';

/** AudioHealth.backend for this path (0 SDL, 1 SAB ring, 2 tone POC). */
export const AUDIO_BACKEND_WORKLET_WASM = 3;
/** Web Audio's render quantum: the only buffering between the engine and the device. */
const QUANTUM_FRAMES = 128;
const READY_TIMEOUT_MS = 15000;
/** Floats per sample chunk (256 KB): what one message may copy on the audio thread. */
const SAMPLE_CHUNK_FLOATS = 1 << 16;

/** A sample on its way to the worklet: planar PCM copied out of the UI heap, sent from `offset`. */
interface SampleTransfer {
  id: number;
  generation: number;
  channels: number;
  frames: number;
  rate: number;
  pcm: Float32Array;
  offset: number;
}

/** What the engine processor posts back (wasm/audio_worklet/engineProcessor.js). */
interface EngineMessage {
  type: string;
  message?: string;
  id?: number;
  generation?: number;
  remaining?: number;
  /** recordStopped: frames the processor wrote into the take's ring, and quanta it dropped (in frames). */
  frames?: number;
  dropped?: number;
  /** recordStarted: the stems it taps. */
  stems?: number;
}

/** How a take's tap in the engine processor ended. */
export interface EngineRecordResult {
  frames: number;
  dropped: number;
}

/** How long Rec and Stop wait for the processor's answer (Stop then drains what reached the ring). */
const RECORD_REPLY_TIMEOUT_MS = 2000;

const assetUrl = (file: string) => versionedAssetUrl(`wasm/${file}`, window.location.href);

export interface WorkletEngineBackend extends ScriptEngineLink {
  start(): Promise<void>;
  /** Transport stop leaves the engine running: it renders silence until Play. */
  stop(): void;
  dispose(): void;
  isRunning(): boolean;
  /** Called when the engine's processor throws (`onprocessorerror`): the node is dead until recreated. */
  setProcessorErrorHandler(handler: ((message: string) => void) | null): void;
  getContext(): AudioContext | null;
  getStats(): WorkletRingStats | null;
  getHealth(): AudioHealth | null;
  /** Mono mic ring the capture worklet writes straight into (no main-thread hop). */
  getInputRing(): SharedArrayBuffer | null;
  setInputActive(active: boolean): void;
  /** Notes the engine played, for GraphNotePump. */
  graphNotes: GraphNoteSource;
  /** What recording note clips captured, for ClipRecordPump. */
  clipRecords: ClipRecordSource;
  /** Once per frame: mirror beat, peaks and scope samples into the UI module. */
  syncToMain(): void;
  /** Seconds between a block leaving the engine and reaching the speakers. */
  outputLatencySeconds(): number;
  /** Timed notes the engine found already rendered (NoteClock widens its margin on these). */
  lateNoteCount(): number;
  /**
   * A take starts: from the next quantum the processor writes master and stem frames (`stems`:
   * module ids, AudioGraphEngine::setStemTaps) into `ring` (createRecordRing) for the take writer.
   */
  startRecording(ring: SharedArrayBuffer, stems: number[]): Promise<void>;
  /** Ends the tap; resolves with what it wrote (null if the processor did not answer in time). */
  stopRecording(): Promise<EngineRecordResult | null>;
}

let compiledEngine: Promise<WebAssembly.Module> | null = null;

/**
 * Compiles the engine .wasm on the main thread (the worklet has no fetch). Cached, so the app
 * can start it early and Play only waits for whatever is left.
 */
export function compileWorkletEngine(): Promise<WebAssembly.Module> {
  if (!compiledEngine) {
    const url = assetUrl('BespokeSynthWASM_audio.wasm');
    compiledEngine = (async () => {
      const response = await fetch(url);
      if (!response.ok) throw new Error(`audio engine ${url}: HTTP ${response.status}`);
      if (
        typeof WebAssembly.compileStreaming === 'function' &&
        response.headers.get('content-type')?.includes('wasm')
      ) {
        return WebAssembly.compileStreaming(response);
      }
      return WebAssembly.compile(await response.arrayBuffer());
    })();
    compiledEngine.catch(() => {
      compiledEngine = null;
    });
  }
  return compiledEngine;
}

/** Retry interval for queued note-offs while the event ring is full (about one render frame). */
const EVENT_FLUSH_MS = 8;

export function createWorkletEngineBackend(module: BespokeSynthModule): WorkletEngineBackend {
  let processorErrorHandler: ((message: string) => void) | null = null;
  let ctx: AudioContext | null = null;
  let node: AudioWorkletNode | null = null;
  let running = false;
  let events: SabRing | null = null;
  let input: SabRing | null = null;
  let midiOut: SabRing | null = null;
  let clips: SabRing | null = null;
  let analysis: AnalysisRing | null = null;
  let status: StatusBlock | null = null;
  let taps: TapShare | null = null;
  let tapSeq = 0;
  /** Signal taps for the live cables: the same share layout, a sequence number and the bus bytes. */
  let signals: TapShare | null = null;
  let signalSeq = 0;
  let sentWatchGeneration = -1;
  let flushScheduled = false;
  let pendingReset = false;
  /** Modules whose clip changed since the last message about it. */
  const changedClips = new Set<number>();
  /** Generation of each sample id the engine holds (index = id; 0 or absent = none). */
  let sentGenerations: number[] = [];
  /** Samples on their way to the worklet, one chunk in flight each. */
  const sampleTransfers = new Map<number, SampleTransfer>();
  let analysisTotal = 0;
  const analysisScratch = new Float32Array(ANALYSIS_RING_FRAMES);
  let scratchPtr = 0;
  let scratchBytes = 0;
  let lastError: string | null = null;
  let recordStopped: ((result: EngineRecordResult | null) => void) | null = null;
  let recordStarted: ((error: string | null) => void) | null = null;

  /** One grow-only main-heap scratch buffer for the small int/float hand-offs below. */
  const scratch = (bytes: number): number => {
    if (scratchPtr && scratchBytes >= bytes) return scratchPtr;
    if (scratchPtr) module._free(scratchPtr);
    scratchBytes = Math.max(bytes, 64);
    scratchPtr = wasmMalloc(module, scratchBytes);
    return scratchPtr;
  };

  /** Posts the next chunk of a sample transfer; the worklet acknowledges each before the next. */
  const sendSampleChunk = (transfer: SampleTransfer) => {
    if (!node) return;
    const end = Math.min(transfer.pcm.length, transfer.offset + SAMPLE_CHUNK_FLOATS);
    const chunk = transfer.pcm.slice(transfer.offset, end);
    const { id, generation, channels, frames, rate, offset } = transfer;
    node.port.postMessage({ type: 'sampleChunk', id, generation, channels, frames, rate, offset, pcm: chunk }, [
      chunk.buffer,
    ]);
    transfer.offset = end;
  };

  /** Samples the UI module (re)loaded since the last call, under the same ids and generations. */
  const sendNewSamples = () => {
    if (!node) return;
    const count = module._bespoke_get_sample_count();
    for (let id = 0; id < count; id += 1) {
      const generation = module._bespoke_get_sample_generation(id);
      if (generation === 0 || generation === (sentGenerations[id] ?? 0)) continue;
      const infoPtr = scratch(16);
      if (!module._bespoke_get_sample_info(id, infoPtr)) continue;
      const [channels, frames, rate, planarPtr] = new Int32Array(module.HEAPU8.buffer, infoPtr, 4);
      const pcm = new Float32Array(module.HEAPU8.buffer, planarPtr, channels * frames).slice();
      const transfer: SampleTransfer = { id, generation, channels, frames, rate, pcm, offset: 0 };
      sampleTransfers.set(id, transfer);
      sendSampleChunk(transfer);
      sentGenerations[id] = generation;
    }
  };

  /** The worklet took a chunk: send the next, or finish (remaining 0) or give up (-1). */
  const onSampleAck = (id: number, generation: number, remaining: number) => {
    const transfer = sampleTransfers.get(id);
    if (!transfer || transfer.generation !== generation) return; // superseded or evicted
    if (remaining > 0 && transfer.offset < transfer.pcm.length) {
      sendSampleChunk(transfer);
      return;
    }
    sampleTransfers.delete(id);
    if (remaining !== 0) console.error(`Audio engine: sample ${id} did not load`);
  };

  /** Samples the UI module evicted: after the snapshot that stopped naming them, drop the engine's copy. */
  const relayEvictions = () => {
    if (!node) return;
    for (let id = 0; id < sentGenerations.length; id += 1) {
      if (!sentGenerations[id] || module._bespoke_get_sample_generation(id) !== 0) continue;
      node.port.postMessage({ type: 'evictSample', id });
      sampleTransfers.delete(id);
      sentGenerations[id] = 0;
    }
  };

  /** Copies what `encode` wrote out of the UI heap, or null when there was nothing. */
  const encoded = (encode: (lengthPtr: number) => number): Uint8Array<ArrayBuffer> | null => {
    const lengthPtr = scratch(4);
    const ptr = encode(lengthPtr);
    const length = new Int32Array(module.HEAPU8.buffer, lengthPtr, 1)[0];
    return ptr && length > 0 ? new Uint8Array(module.HEAPU8.slice(ptr, ptr + length)) : null;
  };

  const flushGraph = () => {
    flushScheduled = false;
    // The snapshot has every clip as it is now.
    changedClips.clear();
    if (!node) return;
    // Samples first: the snapshot's sampler params refer to them by id.
    sendNewSamples();
    const bytes = encoded((lengthPtr) => module._bespoke_encode_audio_graph(lengthPtr));
    if (!bytes) return;
    node.port.postMessage({ type: 'snapshot', bytes: bytes.buffer, reset: pendingReset }, [bytes.buffer]);
    pendingReset = false;
    relayEvictions();
  };

  /** A knob drag publishes per pointer event; one microtask coalesces a burst into one post. */
  const scheduleFlush = () => {
    if (flushScheduled) return;
    flushScheduled = true;
    queueMicrotask(flushGraph);
  };

  /** Clip edits go alone, once per microtask however many there were. */
  const flushClips = () => {
    for (const moduleId of changedClips) {
      const bytes = encoded((lengthPtr) => module._bespoke_encode_note_clip(moduleId, lengthPtr));
      if (bytes) node?.port.postMessage({ type: 'noteClip', bytes: bytes.buffer }, [bytes.buffer]);
    }
    changedClips.clear();
  };

  const waitForReady = (target: AudioWorkletNode) =>
    new Promise<void>((resolve, reject) => {
      const timer = window.setTimeout(() => reject(new Error('audio engine did not start in time')), READY_TIMEOUT_MS);
      target.port.onmessage = (event: MessageEvent<EngineMessage>) => {
        if (event.data.type === 'ready') {
          window.clearTimeout(timer);
          target.port.onmessage = onEngineMessage;
          resolve();
        } else if (event.data.type === 'error') {
          window.clearTimeout(timer);
          reject(new Error(event.data.message || 'audio engine failed'));
        } else {
          // Chunks posted before the engine started are acknowledged before 'ready'.
          onEngineMessage(event);
        }
      };
    });

  const onEngineMessage = (event: MessageEvent<EngineMessage>) => {
    const data = event.data;
    if (data.type === 'error') {
      lastError = data.message ?? 'audio engine error';
      console.error('Audio engine:', lastError);
    } else if (data.type === 'sampleAck') {
      onSampleAck(data.id ?? -1, data.generation ?? 0, data.remaining ?? -1);
    } else if (data.type === 'recordStarted' || data.type === 'recordError') {
      const settle = recordStarted;
      recordStarted = null;
      settle?.(data.type === 'recordError' ? (data.message ?? 'the engine could not start recording') : null);
    } else if (data.type === 'recordStopped') {
      const resolve = recordStopped;
      recordStopped = null;
      resolve?.({ frames: data.frames ?? 0, dropped: data.dropped ?? 0 });
    }
  };

  const outputLatencySeconds = () => (ctx ? (ctx.baseLatency || 0) + (ctx.outputLatency || 0) : 0);

  const graphNotes: GraphNoteSource = {
    setCapture(enabled: boolean) {
      if (status) Atomics.store(status.ints, ST_MIDI_CAPTURE, enabled ? 1 : 0);
    },
    drain(out: Int32Array) {
      // The worklet publishes whole records, so a drain never ends inside one.
      return midiOut ? ringDrainWords(midiOut, out) / MIDI_OUT_WORDS : 0;
    },
  };

  const clipRecords: ClipRecordSource = {
    // As above: whole records only.
    drain: (out: Int32Array) => (clips ? ringDrainWords(clips, out) / CLIP_RECORD_WORDS : 0),
  };

  const teardown = () => {
    running = false;
    const resolve = recordStopped;
    recordStopped = null;
    resolve?.(null);
    const settle = recordStarted;
    recordStarted = null;
    settle?.('the audio engine stopped');
    if (module.bespokeAudioRemote) delete module.bespokeAudioRemote;
    module._bespoke_set_audio_remote(0);
    try {
      node?.disconnect();
    } catch {
      // ignore
    }
    if (node) node.port.onmessage = null;
    node = null;
    // The AudioContext is the page's shared one: a failed or disposed backend leaves it for the next.
    ctx = null;
  };

  return {
    async start() {
      if (running) return;
      const gate = workletSupport();
      if (!gate.ok) throw new Error(gate.reason || 'worklet backend unavailable');
      const wasmModule = await compileWorkletEngine();

      ctx = sharedAudioContext.acquire();
      events = createSabRing(EVENT_RING_WORDS);
      input = createSabRing(INPUT_RING_WORDS);
      midiOut = createSabRing(MIDI_OUT_RING_WORDS);
      clips = createSabRing(CLIP_RING_WORDS);
      analysis = createAnalysisRing();
      status = createStatusBlock();
      taps = createTapShare(module._bespoke_tap_bus_bytes());
      tapSeq = 0;
      signals = createTapShare(module._bespoke_signal_bus_bytes());
      signalSeq = 0;
      sentWatchGeneration = -1;
      sentGenerations = [];
      sampleTransfers.clear();
      analysisTotal = 0;

      try {
        await ctx.audioWorklet.addModule(assetUrl('BespokeSynthWASM_audio.js'));
        node = new AudioWorkletNode(ctx, 'bespoke-audio-engine', {
          numberOfInputs: 0,
          numberOfOutputs: 1,
          outputChannelCount: [2],
          processorOptions: {
            wasmModule,
            wireAbi: module._bespoke_get_audio_wire_abi(),
            events: events.sab,
            input: input.sab,
            midiOut: midiOut.sab,
            clips: clips.sab,
            analysis: analysis.sab,
            status: status.sab,
            taps: taps.sab,
            signals: signals.sab,
          },
        });
        node.onprocessorerror = () => {
          lastError = 'audio engine processor threw; output is silent';
          console.error(lastError);
          processorErrorHandler?.(lastError);
        };
        await waitForReady(node);
      } catch (error) {
        teardown();
        throw error;
      }

      module._bespoke_set_external_audio(1);
      module._bespoke_set_external_sample_rate(ctx.sampleRate);
      module._bespoke_set_audio_backend_id(AUDIO_BACKEND_WORKLET_WASM);
      module._bespoke_reset_audio_health();
      // Note-offs wait for room instead of being dropped: a lost one would hold its voice.
      const writer = new EventRingWriter(events, () => {
        window.setTimeout(() => {
          writer.tick();
        }, EVENT_FLUSH_MS);
      });
      module.bespokeAudioRemote = {
        event: (head, a, b, c) => writer.push(head, a, b, c),
        graphChanged: (reset) => {
          if (reset) pendingReset = true;
          scheduleFlush();
        },
        clipChanged: (moduleId) => {
          if (flushScheduled) return;
          if (changedClips.size === 0) queueMicrotask(flushClips);
          changedClips.add(moduleId);
        },
      };
      // From here every publish reaches the worklet; send what exists now right away.
      module._bespoke_set_audio_remote(1);
      flushGraph();

      node.connect(ctx.destination);
      if (ctx.state === 'suspended') await ctx.resume();
      running = true;
    },

    stop() {
      // Nothing to do: transport state travels with the snapshot.
    },

    dispose() {
      teardown();
      if (scratchPtr) module._free(scratchPtr);
      scratchPtr = 0;
      scratchBytes = 0;
      module._bespoke_set_external_audio(0);
      module._bespoke_set_audio_backend_id(0);
    },

    isRunning() {
      return running;
    },

    setProcessorErrorHandler(handler) {
      processorErrorHandler = handler;
    },

    getContext() {
      return ctx;
    },

    getStats() {
      if (!status) return null;
      return {
        lookaheadFrames: QUANTUM_FRAMES,
        lookaheadFloorFrames: QUANTUM_FRAMES,
        depthFrames: 0,
        capacityFrames: QUANTUM_FRAMES,
        // Quanta that took longer than their own duration, each one quantum at risk.
        underrunFrames: status.doubles[SLOT_UNDERRUN_COUNT] * QUANTUM_FRAMES,
        outputLatencyMs: outputLatencySeconds() * 1000,
      };
    },

    getHealth() {
      if (!status || Atomics.load(status.ints, ST_READY) !== 1) return null;
      const d = status.doubles;
      const blockTimeHistogram: number[] = [];
      for (let i = 0; i < BLOCK_TIME_BUCKETS; i += 1) blockTimeHistogram.push(d[SLOT_BLOCK_TIME_HISTOGRAM + i]);
      return {
        backend: AUDIO_BACKEND_WORKLET_WASM,
        callbackCount: d[SLOT_CALLBACK_COUNT],
        underrunCount: d[SLOT_UNDERRUN_COUNT],
        externalUnderrunCount: 0,
        lastCallbackIntervalMs: d[SLOT_LAST_INTERVAL_MS],
        lastProcessTimeMs: d[SLOT_LAST_PROCESS_MS],
        maxProcessTimeMs: d[SLOT_MAX_PROCESS_MS],
        cpuLoad: d[SLOT_CPU_LOAD],
        queueDepthFrames: 0,
        maxQueueDepthFrames: 0,
        capacityFrames: QUANTUM_FRAMES,
        noteDropCount: d[SLOT_NOTE_DROP_COUNT],
        audioHeapBytes: d[SLOT_HEAP_BYTES],
        snapshotCount: d[SLOT_SNAPSHOT_COUNT],
        eventDropCount: events ? Atomics.load(events.header, RING_DROPPED) : 0,
        engineError: lastError ?? undefined,
        blockTimeHistogram,
        rtAllocations: d[SLOT_RT_ALLOCATIONS],
        rtFrees: d[SLOT_RT_FREES],
        rtLocks: d[SLOT_RT_LOCKS],
        rtCountsAllocations: d[SLOT_RT_COUNTS_ALLOCATIONS] === 1,
        timedNotes: d[SLOT_TIMED_NOTES],
        lateNotes: d[SLOT_LATE_NOTES],
        splitBlocks: d[SLOT_SPLIT_BLOCKS],
        directScriptNotes: d[SLOT_DIRECT_SCRIPT_NOTES],
        engineScope: d[SLOT_ENGINE_SCOPE],
      };
    },

    lateNoteCount() {
      return status ? status.doubles[SLOT_LATE_NOTES] : 0;
    },

    startRecording(ring: SharedArrayBuffer, stems: number[]) {
      if (!node) return Promise.reject(new Error('the audio engine is not running'));
      recordStarted?.('a newer take started');
      const target = node;
      return new Promise<void>((resolve, reject) => {
        let timer = 0;
        const settle = (error: string | null) => {
          window.clearTimeout(timer);
          if (recordStarted === settle) recordStarted = null;
          if (error) reject(new Error(error));
          else resolve();
        };
        timer = window.setTimeout(() => settle('the audio engine did not answer'), RECORD_REPLY_TIMEOUT_MS);
        recordStarted = settle;
        target.port.postMessage({ type: 'recordStart', ring, stems });
      });
    },

    stopRecording() {
      if (!node) return Promise.resolve(null);
      recordStopped?.(null);
      const target = node;
      return new Promise<EngineRecordResult | null>((resolve) => {
        let timer = 0;
        const finish = (result: EngineRecordResult | null) => {
          window.clearTimeout(timer);
          if (recordStopped === finish) recordStopped = null;
          resolve(result);
        };
        timer = window.setTimeout(() => finish(null), RECORD_REPLY_TIMEOUT_MS);
        recordStopped = finish;
        target.port.postMessage({ type: 'recordStop' });
      });
    },

    openScriptChannel(moduleId: number) {
      if (!node || !running) return null;
      const channel = createScriptChannel();
      node.port.postMessage({ type: 'scriptChannel', moduleId, ring: channel.ring.sab, clock: channel.clock.sab });
      return channel;
    },

    closeScriptChannel(channel) {
      Atomics.store(channel.clock.ints, CLOCK_CLOSED, 1);
    },

    getInputRing() {
      return input?.sab ?? null;
    },

    setInputActive(active: boolean) {
      if (status) Atomics.store(status.ints, ST_INPUT_ACTIVE, active ? 1 : 0);
    },

    graphNotes,
    clipRecords,

    syncToMain() {
      if (!status || !analysis || !running) return;
      module._bespoke_set_remote_audio_status(
        status.doubles[SLOT_BEAT],
        takePeak(status, ST_PEAK_L),
        takePeak(status, ST_PEAK_R),
        takePeak(status, ST_PEAK_INPUT),
      );
      const { total, count } = readAnalysisRing(analysis, analysisTotal, analysisScratch);
      analysisTotal = total;
      if (count > 0) {
        const ptr = scratch(count * 4);
        module.HEAPF32.set(analysisScratch.subarray(0, count), ptr >> 2);
        module._bespoke_push_analysis_samples(ptr, count);
      }
      const seq = taps ? Atomics.load(taps.seq, 0) : tapSeq;
      if (taps && seq !== tapSeq) {
        tapSeq = seq;
        // The first call allocates the mirror (and may grow the heap): read HEAPU8 after it.
        const mirror = module._bespoke_tap_mirror_ptr();
        module.HEAPU8.set(taps.bytes, mirror);
      }
      // Live cables: tell the engine which outputs are on screen, and mirror what it heard.
      const watchGeneration = module._bespoke_signal_watch_generation();
      if (node && watchGeneration !== sentWatchGeneration) {
        sentWatchGeneration = watchGeneration;
        const ptr = scratch(MAX_SIGNAL_WATCHES * 8);
        const count = module._bespoke_signal_watches(ptr, MAX_SIGNAL_WATCHES);
        const watches = new Int32Array(count * 2);
        watches.set(new Int32Array(module.HEAPU8.buffer, ptr, count * 2));
        node.port.postMessage({ type: 'signalWatches', watches }, [watches.buffer]);
      }
      const signalNow = signals ? Atomics.load(signals.seq, 0) : signalSeq;
      if (signals && signalNow !== signalSeq) {
        signalSeq = signalNow;
        // Word 1 of the header: the bytes the processor last published (the watched slots only).
        const used = Math.min(Atomics.load(signals.seq, 1), signals.bytes.length);
        const mirror = module._bespoke_signal_mirror_ptr();
        module.HEAPU8.set(signals.bytes.subarray(0, used), mirror);
      }
    },

    outputLatencySeconds,
  };
}
