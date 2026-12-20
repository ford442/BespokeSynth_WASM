import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';

/**
 * Takes the blocks a main-thread player (the SAB ring or the message-port player) renders while a
 * take records. Called right after `_bespoke_process_audio_block`, with the block still in the heap.
 */
export interface BlockTap {
  captureBlock(module: BespokeSynthModule, interleavedPtr: number, frames: number): void;
}

/** Where batched frames go: the take writer worker (`postMessage` with the buffer transferred). */
export interface ChunkSink {
  postChunk(samples: Float32Array): void;
}

/** Frames per posted chunk: ~170 ms at 48 kHz, few messages and little held back on Stop. */
export const TAP_CHUNK_FRAMES = 8192;

/**
 * Batches master + stem frames from the UI module into interleaved chunks for the take writer:
 * per frame, master L and R, then L and R of each stem (bespoke_get_stem_buffer). Used when the
 * graph renders on the main thread, so the take is exactly what was rendered, however the player
 * fared on the way to the speakers.
 */
export class MainThreadBlockTap implements BlockTap {
  readonly width: number;
  readonly stems: number;
  private readonly sink: ChunkSink;
  private readonly chunkFrames: number;
  private chunk: Float32Array;
  private filled = 0;
  private total = 0;

  constructor(sink: ChunkSink, stems: number, chunkFrames = TAP_CHUNK_FRAMES) {
    this.sink = sink;
    this.stems = stems;
    this.width = 2 + stems * 2;
    this.chunkFrames = Math.max(1, chunkFrames);
    this.chunk = new Float32Array(this.chunkFrames * this.width);
  }

  /** Frames taken so far (posted or waiting in the current chunk). */
  get frames(): number {
    return this.total;
  }

  captureBlock(module: BespokeSynthModule, interleavedPtr: number, frames: number): void {
    // Growth replaces the heap buffer: take the view after the call that rendered the block.
    const heap = module.HEAPF32;
    const master = interleavedPtr >> 2;
    const stemStarts: number[] = [];
    for (let s = 0; s < this.stems; s += 1) {
      stemStarts.push(module._bespoke_get_stem_buffer(s, 0) >> 2, module._bespoke_get_stem_buffer(s, 1) >> 2);
    }
    for (let i = 0; i < frames; i += 1) {
      let at = this.filled * this.width;
      this.chunk[at++] = heap[master + i * 2];
      this.chunk[at++] = heap[master + i * 2 + 1];
      for (const start of stemStarts) this.chunk[at++] = start > 0 ? heap[start + i] : 0;
      this.filled += 1;
      this.total += 1;
      if (this.filled === this.chunkFrames) this.flush();
    }
  }

  /** Posts the partial chunk (on Stop). */
  flush(): void {
    if (this.filled === 0) return;
    const full = this.filled === this.chunkFrames;
    const out = full ? this.chunk : this.chunk.slice(0, this.filled * this.width);
    this.sink.postChunk(out);
    this.filled = 0;
    // A transferred buffer is gone; a sliced one left ours intact.
    if (full) this.chunk = new Float32Array(this.chunkFrames * this.width);
  }
}
