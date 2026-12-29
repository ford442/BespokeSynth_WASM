import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { CLIP_RECORD_WORDS } from '../audio/engineShared';

/** Records from an engine outside the UI module (the AudioWorklet engine's shared ring). */
export interface ClipRecordSource {
  /** Copies whole records (ClipRecord, ClipCapture.h) into `out`; returns how many. */
  drain(out: Int32Array): number;
}

/** Records per call; the canvas publishes the clip once for each batch. */
export const CLIP_RECORD_BATCH = 256;
/** Both rings hold 1024 records, so a poll never needs more rounds than this. */
const MAX_ROUNDS = 8;
const POLL_MS = 16;

/**
 * Takes the notes played into recording note clips from the engine to the canvas, which adds them to
 * the clips. The engine that plays may be the worklet's (its records come through `source`) or the one
 * in this module (which bespoke_pump_clip_records reads itself).
 */
export class ClipRecordPump {
  private timer: ReturnType<typeof setInterval> | null = null;
  private module: BespokeSynthModule | null = null;
  private bufferPtr = 0;
  private source: ClipRecordSource | null = null;
  private readonly records = new Int32Array(CLIP_RECORD_BATCH * CLIP_RECORD_WORDS);
  private readonly getModule: () => BespokeSynthModule | null;

  constructor(getModule: () => BespokeSynthModule | null) {
    this.getModule = getModule;
  }

  start(): void {
    this.timer ??= setInterval(() => this.tick(), POLL_MS);
  }

  stop(): void {
    if (this.timer !== null) clearInterval(this.timer);
    this.timer = null;
    this.tick(); // what was played stays
    if (this.module && this.bufferPtr) this.module._free(this.bufferPtr);
    this.bufferPtr = 0;
  }

  /** Switches to (or, with null, away from) a worklet engine's ring, after taking what is in the old one. */
  setSource(source: ClipRecordSource | null): void {
    if (source === this.source) return;
    this.tick();
    this.source = source;
  }

  /** One poll; returns how many records went to the canvas. */
  tick(): number {
    const module = this.getModule();
    if (!module) return 0;
    if (module !== this.module) {
      this.module = module;
      this.bufferPtr = 0;
    }
    let applied = 0;
    for (let round = 0; round < MAX_ROUNDS; round += 1) {
      const got = this.source ? this.copyRecords(module, this.source) : 0;
      const taken = module._bespoke_pump_clip_records(this.bufferPtr, got);
      applied += taken;
      if (taken < CLIP_RECORD_BATCH) break;
    }
    return applied;
  }

  private copyRecords(module: BespokeSynthModule, source: ClipRecordSource): number {
    if (!this.bufferPtr) this.bufferPtr = module._malloc(this.records.byteLength);
    if (!this.bufferPtr) return 0; // no memory: they wait in the ring
    const got = source.drain(this.records);
    if (got > 0) {
      // The build exports HEAPU8 but not HEAP32, and growth replaces the buffer, so view it now.
      new Int32Array(module.HEAPU8.buffer, this.bufferPtr, this.records.length).set(
        this.records.subarray(0, got * CLIP_RECORD_WORDS),
      );
    }
    return got;
  }
}
