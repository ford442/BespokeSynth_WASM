/** Pinned controls and snapshot slots, from bespoke_get_performance_json. */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readJson } from './wasmStrings';

export interface PinnedControl {
  module: number;
  control: string;
  wide: boolean;
}

export interface SceneSlot {
  filled: boolean;
  name: string;
  /** CSS colour. */
  color: string;
  colorIndex: number;
  /** Controls the slot holds. */
  count: number;
}

export interface SceneBank {
  id: number;
  /** Slot in force and slot waiting for its beat or bar; -1 for none. */
  active: number;
  pending: number;
  /** Of the morph to `active`: 1 when it has arrived. */
  progress: number;
  /** Controls no slot can hold: changing them rebuilds the sound. */
  leftOut: string[];
  slots: SceneSlot[];
}

export interface PerformanceState {
  pins: PinnedControl[];
  scenes: SceneBank[];
}

export const SCENE_COLORS = 8;

export function readPerformance(module: BespokeSynthModule): PerformanceState {
  return readJson<PerformanceState>(module, module._bespoke_get_performance_json(), { pins: [], scenes: [] });
}

export function slotLabel(slot: SceneSlot, index: number): string {
  return slot.name || `Slot ${index + 1}`;
}

/** Bar and beat as musicians count them, from 1, in 4/4. */
export function formatPosition(beat: number): string {
  const whole = Math.max(0, Math.floor(beat));
  return `${Math.floor(whole / 4) + 1}.${(whole % 4) + 1}`;
}

/** Level of a peak on a meter that spans 60 dB: 0 (silent) to 1 (full scale). */
export function meterLevel(peak: number): number {
  if (!(peak > 0)) return 0;
  return Math.min(1, Math.max(0, 1 + (20 * Math.log10(peak)) / 60));
}
