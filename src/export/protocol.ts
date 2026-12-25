/** Messages between the export dialog and its Worker (exportWorker.ts). */

import type { ExportOptions } from './plan';

export interface ExportSample {
  id: number;
  generation: number;
  channels: number;
  sampleRate: number;
  /** Planar: every frame of channel 0, then of channel 1. */
  pcm: Float32Array;
}

export interface ExportLoop {
  moduleId: number;
  channels: number;
  pcm: Float32Array;
}

export interface ExportRequest {
  type: 'render';
  wasmModule: WebAssembly.Module;
  /** BespokeSynthWASM_audio.js, the DSP-only module's glue. */
  glueUrl: string;
  wireAbi: number;
  engineRate: number;
  bpm: number;
  /** bespoke_encode_offline_graph's bytes. */
  snapshot: Uint8Array;
  samples: ExportSample[];
  loops: ExportLoop[];
  /** The file name without extension. */
  name: string;
  options: ExportOptions;
}

export type ExportPhase = 'render' | 'tail' | 'encode';

export type ExportReply =
  | { type: 'progress'; phase: ExportPhase; fraction: number }
  | { type: 'done'; bytes: Uint8Array<ArrayBuffer>; fileName: string; seconds: number; stillSounding: boolean }
  | { type: 'error'; message: string };
