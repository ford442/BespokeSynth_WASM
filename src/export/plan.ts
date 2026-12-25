/** What an export is asked for, and the arithmetic around it (no DOM, no WASM). */

import type { WavBits } from './wav';

export interface ExportLength {
  unit: 'bars' | 'seconds';
  value: number;
}

export interface ExportStem {
  id: number;
  name: string;
}

export interface ExportOptions {
  length: ExportLength;
  /** Keep rendering after the length, without new notes, until it is silent. */
  tail: boolean;
  bits: WavBits;
  /** Output rate in Hz; the patch renders at the engine's rate and is converted. */
  sampleRate: number;
  normalize: boolean;
  /** Empty: the master only. Else the master and one file per stem, zipped. */
  stems: ExportStem[];
}

/** AudioGraphEngine::kMaxStemTaps. */
export const MAX_EXPORT_STEMS = 8;
export const MAX_SECONDS = 600;
/** The longest tail; a patch that still sounds then (a drone, a looper) is faded out. */
export const MAX_TAIL_SECONDS = 30;
/** Silence this long ends the tail: longer than the longest delay time, so echoes are not cut off. */
export const SILENCE_SECONDS = 6;
/** About -80 dBFS. */
export const SILENCE_LEVEL = 1e-4;
export const NORMALIZE_PEAK_DB = -1;
/** What the Worker may hold in float tracks before encoding. */
const MAX_TRACK_BYTES = 768 * 1024 * 1024;

export function lengthSeconds(length: ExportLength, bpm: number): number {
  if (length.unit === 'seconds') return length.value;
  const beatsPerBar = 4;
  return (length.value * beatsPerBar * 60) / (bpm > 0 ? bpm : 120);
}

/** Why the request cannot run, or null. */
export function exportProblem(options: ExportOptions, bpm: number, engineRate: number): string | null {
  const seconds = lengthSeconds(options.length, bpm);
  if (!Number.isFinite(seconds) || seconds <= 0) return 'Enter a length above zero.';
  if (seconds > MAX_SECONDS) return `The longest export is ${MAX_SECONDS / 60} minutes.`;
  if (options.stems.length > MAX_EXPORT_STEMS) return `Choose at most ${MAX_EXPORT_STEMS} stems.`;
  const tracks = 1 + options.stems.length;
  const longest = seconds + (options.tail ? MAX_TAIL_SECONDS : 0);
  const bytes = longest * Math.max(engineRate, options.sampleRate) * 2 * 4 * tracks;
  if (bytes > MAX_TRACK_BYTES) return 'That is too long for this many stems. Shorten it or choose fewer.';
  return null;
}

/** The one gain that puts `peak` (over every track, so stems still sum to the mix) at -1 dBFS. */
export function normalizeGain(peak: number): number {
  return peak > 0 ? 10 ** (NORMALIZE_PEAK_DB / 20) / peak : 1;
}

/** A name safe as a file name on every OS; `fallback` when nothing is left. */
export function safeFileName(name: string, fallback: string): string {
  const cleaned = name
    .normalize('NFKC')
    .replace(/[^\p{Letter}\p{Number} _.-]+/gu, '-')
    .replace(/\s+/g, ' ')
    .replace(/^[ .-]+|[ .-]+$/g, '')
    .slice(0, 64);
  return cleaned || fallback;
}

export function stemEntryName(index: number, name: string): string {
  return `${String(index + 1).padStart(2, '0')}-${safeFileName(name, 'stem')}.wav`;
}
