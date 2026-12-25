/** The render loop of an export, over any engine that renders blocks (the Worker's, or a test's). */

import { MAX_TAIL_SECONDS, SILENCE_LEVEL, SILENCE_SECONDS } from './plan';

export interface BlockEngine {
  /**
   * Renders the next `frames` (at most BLOCK_FRAMES) and returns one buffer per channel: master
   * left and right, then each stem's. The buffers are only read until the next call.
   */
  render(frames: number): Float32Array[];
  setTailMode(enabled: boolean): void;
}

export const BLOCK_FRAMES = 128;
const FADE_SECONDS = 1;

export interface RenderRequest {
  /** Length asked for. */
  frames: number;
  tail: boolean;
  sampleRate: number;
}

export interface Rendered {
  channels: Float32Array[];
  frames: number;
  /** The tail hit its limit while still audible and was faded out. */
  stillSounding: boolean;
}

export function renderChannels(
  engine: BlockEngine,
  request: RenderRequest,
  onProgress: (fraction: number, tail: boolean) => void,
): Rendered {
  const { frames, tail, sampleRate } = request;
  const tailLimit = tail ? Math.round(MAX_TAIL_SECONDS * sampleRate) : 0;
  const silence = Math.round(SILENCE_SECONDS * sampleRate);
  const capacity = frames + tailLimit;
  /** One buffer per channel, made when the first block says how many there are. */
  const channels: Float32Array[] = [];
  let written = 0;
  /** One past the last frame above the silence level on any channel. */
  let audibleEnd = 0;
  let nextReport = 0;

  const renderBlock = (count: number): void => {
    const block = engine.render(count);
    if (channels.length === 0) channels.push(...block.map(() => new Float32Array(capacity)));
    for (let c = 0; c < channels.length; c += 1) {
      const source = block[c];
      const target = channels[c];
      for (let i = 0; i < count; i += 1) {
        const value = source[i];
        target[written + i] = value;
        if ((value > SILENCE_LEVEL || value < -SILENCE_LEVEL) && written + i >= audibleEnd) audibleEnd = written + i + 1;
      }
    }
    written += count;
  };

  const report = (fraction: number, inTail: boolean): void => {
    if (written < nextReport) return;
    nextReport = written + sampleRate / 4;
    onProgress(fraction, inTail);
  };

  while (written < frames) {
    renderBlock(Math.min(BLOCK_FRAMES, frames - written));
    report(written / frames, false);
  }

  let stillSounding = false;
  let length = frames;
  if (tail) {
    engine.setTailMode(true);
    nextReport = written;
    // Quiet since the later of the last sound and the end of the length.
    while (written < capacity && written - Math.max(audibleEnd, frames) < silence) {
      renderBlock(Math.min(BLOCK_FRAMES, capacity - written));
      report((written - frames) / tailLimit, true);
    }
    stillSounding = written >= capacity && capacity - audibleEnd < silence;
    length = stillSounding ? capacity : Math.max(frames, audibleEnd);
  }

  const result = channels.map((channel) => channel.subarray(0, length));
  if (stillSounding) {
    const fade = Math.min(length, Math.round(FADE_SECONDS * sampleRate));
    for (const channel of result) {
      for (let i = 0; i < fade; i += 1) channel[length - 1 - i] *= i / fade;
    }
  }
  return { channels: result, frames: length, stillSounding };
}
