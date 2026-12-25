import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { MIDI_OUT_WORDS, floatFromBits } from '../audio/engineShared';
import { plainNoteBytes, type MidiOutNote } from '../mpe/mpeOutput';

/** Where decoded graph notes go; MidiOutputRouter satisfies it. */
export interface GraphNoteSink {
  hasOutput(): boolean;
  sendNote(note: MidiOutNote, timestamp?: number): void;
}

/** Graph notes from an engine outside the UI module (the AudioWorklet engine's shared ring). */
export interface GraphNoteSource {
  setCapture(enabled: boolean): void;
  /** Copies notes (bespoke_drain_graph_notes records) into `out`; returns how many notes. */
  drain(out: Int32Array): number;
}

/** Events per drain call; matches the stack buffer in bespoke_drain_graph_notes. */
export const GRAPH_NOTE_BATCH = 64;
/** The engine ring holds 512 notes, so a drain loop never needs more rounds than this. */
const MAX_ROUNDS = 8;
const POLL_MS = 8;

/** Record `index` of a drained batch: the inverse of packMidiOutNote (MidiOutWire.h). */
export function unpackGraphNote(words: Int32Array, index = 0): MidiOutNote {
  const at = index * MIDI_OUT_WORDS;
  const packed = words[at];
  const pressureSlide = words[at + 3];
  const on = ((packed >> 20) & 1) === 1;
  return {
    kind: ((packed >> 21) & 1) === 1 ? 'expression' : on ? 'on' : 'off',
    pitch: packed & 0x7f,
    velocity: (packed >> 8) & 0xff,
    channel: (packed >> 16) & 0x0f,
    noteId: words[at + 1],
    expression: {
      bend: floatFromBits(words[at + 2]),
      pressure: (pressureSlide & 0xffff) / 0xffff,
      slide: (pressureSlide >>> 16) / 0xffff,
    },
  };
}

export interface GraphNotePumpOptions {
  /** How long after "now" the audible result of a drained note lands (queued audio ahead of the speakers). */
  latencyMs?: () => number;
  now?: () => number;
}

/**
 * Forwards the notes the audio graph plays (sequencers, drum machine, scripts, arpeggiator, chorder...)
 * to the selected MIDI output. The engine only records them while a port is selected, so with no output
 * this costs one poll of a boolean. Performance notes (QWERTY, MIDI in) are echoed by LiveInstrument
 * instead; the engine never reports those, which is what keeps a note from going out twice.
 */
export class GraphNotePump {
  private timer: ReturnType<typeof setInterval> | null = null;
  private module: BespokeSynthModule | null = null;
  private bufferPtr = 0;
  private capturing = false;
  /** The AudioWorklet engine's notes, when it (not the UI module) plays the graph. */
  private source: GraphNoteSource | null = null;
  private readonly sourceBuffer = new Int32Array(GRAPH_NOTE_BATCH * MIDI_OUT_WORDS);
  private latency: () => number;
  /** A take's MIDI capture: gets every graph note at the time it was drained, port or no port. */
  private listener: ((bytes: number[], atMs: number) => void) | null = null;
  private readonly now: () => number;
  private readonly getModule: () => BespokeSynthModule | null;
  private readonly sink: GraphNoteSink;

  constructor(getModule: () => BespokeSynthModule | null, sink: GraphNoteSink, options: GraphNotePumpOptions = {}) {
    this.getModule = getModule;
    this.sink = sink;
    this.latency = options.latencyMs ?? (() => 0);
    this.now = options.now ?? (() => performance.now());
  }

  setLatencySource(latencyMs: () => number): void {
    this.latency = latencyMs;
  }

  start(): void {
    if (this.timer !== null) return;
    this.timer = setInterval(() => this.tick(), POLL_MS);
  }

  stop(): void {
    if (this.timer !== null) clearInterval(this.timer);
    this.timer = null;
    this.release();
  }

  isCapturing(): boolean {
    return this.capturing;
  }

  /**
   * Also hands every graph note to `listener` (a take's MIDI capture) until set to null. The engine
   * records notes while a port is selected or a listener is set; the port only gets them while selected.
   */
  setCaptureListener(listener: ((bytes: number[], atMs: number) => void) | null): void {
    this.listener = listener;
    // Start capturing now: a sequencer note in the next few ms belongs to the take.
    if (listener) this.tick();
  }

  private captureWanted(): boolean {
    return this.listener !== null || this.sink.hasOutput();
  }

  private deliver(note: MidiOutNote, output: boolean, timestamp: number, drainedAt: number): void {
    if (output) this.sink.sendNote(note, timestamp);
    const bytes = plainNoteBytes(note);
    if (bytes) this.listener?.(bytes, drainedAt);
  }

  /** Switches to (or, with null, away from) a worklet engine's note ring. */
  setSource(source: GraphNoteSource | null): void {
    if (source === this.source) return;
    this.release();
    this.module = null;
    this.source = source;
    // Capture now, not on the next poll: notes the engine plays before then (Play right after the
    // switch) would otherwise never reach the port.
    if (source && this.captureWanted()) {
      source.setCapture(true);
      this.capturing = true;
    }
  }

  /** One poll: follows the port selection, then sends whatever the engine queued. Returns the count sent. */
  tick(): number {
    if (this.source) return this.tickSource(this.source);
    const module = this.getModule();
    if (!module) return 0;
    if (module !== this.module) {
      // A fresh module instance knows nothing of our buffer or capture request.
      this.module = module;
      this.bufferPtr = 0;
      this.capturing = false;
    }

    const wanted = this.captureWanted();
    if (wanted !== this.capturing) {
      module._bespoke_set_graph_note_capture(wanted ? 1 : 0);
      this.capturing = wanted;
    }
    if (!wanted) return 0;

    if (!this.bufferPtr) this.bufferPtr = module._malloc(GRAPH_NOTE_BATCH * MIDI_OUT_WORDS * 4);
    if (!this.bufferPtr) return 0; // heap exhausted; try again next tick
    const output = this.sink.hasOutput();
    const drainedAt = this.now();
    const timestamp = drainedAt + Math.max(0, this.latency());
    let sent = 0;
    for (let round = 0; round < MAX_ROUNDS; round += 1) {
      const got = module._bespoke_drain_graph_notes(this.bufferPtr, GRAPH_NOTE_BATCH);
      // The build exports HEAPU8 but not HEAP32, and growth replaces the buffer, so view it after the call.
      const words = new Int32Array(module.HEAPU8.buffer, this.bufferPtr, got * MIDI_OUT_WORDS);
      for (let i = 0; i < got; i += 1) {
        this.deliver(unpackGraphNote(words, i), output, timestamp, drainedAt);
        sent += 1;
      }
      if (got < GRAPH_NOTE_BATCH) break;
    }
    return sent;
  }

  private tickSource(source: GraphNoteSource): number {
    const wanted = this.captureWanted();
    if (wanted !== this.capturing) {
      source.setCapture(wanted);
      this.capturing = wanted;
    }
    if (!wanted) return 0;
    const output = this.sink.hasOutput();
    const drainedAt = this.now();
    const timestamp = drainedAt + Math.max(0, this.latency());
    let sent = 0;
    for (let round = 0; round < MAX_ROUNDS; round += 1) {
      const got = source.drain(this.sourceBuffer);
      for (let i = 0; i < got; i += 1) {
        this.deliver(unpackGraphNote(this.sourceBuffer, i), output, timestamp, drainedAt);
        sent += 1;
      }
      if (got < GRAPH_NOTE_BATCH) break;
    }
    return sent;
  }

  private release(): void {
    if (this.source && this.capturing) this.source.setCapture(false);
    if (this.module && this.capturing) this.module._bespoke_set_graph_note_capture(0);
    if (this.module && this.bufferPtr) this.module._free(this.bufferPtr);
    this.capturing = false;
    this.bufferPtr = 0;
  }
}
