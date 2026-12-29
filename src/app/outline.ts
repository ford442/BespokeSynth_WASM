/** The modules and their controls, from bespoke_get_outline_json. */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';

export interface OutlineControl {
  name: string;
  label: string;
  min: number;
  max: number;
  value: number;
  integer: boolean;
  log: boolean;
  /** Labels of min, min + 1, ...; empty for a numeric control. */
  choices: string[];
}

/** A row of on / off cells a module draws from Mask16 controls (Module::StepRow). */
export interface OutlineStepRow {
  label: string;
  /** What one cell is: "step" or "lane". */
  cell: string;
  /** Cells in use. */
  steps: number;
  /** The controls that hold them, sixteen cells each, cell 1 in the lowest bit of the first. */
  words: Array<{ name: string; value: number }>;
}

export interface OutlineModule {
  id: number;
  type: string;
  name: string;
  /** Has an Audio output, so it can be a stem. */
  audioOut: boolean;
  controls: OutlineControl[];
  /** Holds a note clip (the string property "clip"). */
  clip: boolean;
  steps: OutlineStepRow[];
}

export function parseOutline(json: string): OutlineModule[] {
  try {
    const parsed = JSON.parse(json) as unknown;
    return Array.isArray(parsed) ? (parsed as OutlineModule[]) : [];
  } catch {
    return [];
  }
}

export function readOutline(module: BespokeSynthModule): OutlineModule[] {
  return parseOutline(module.UTF8ToString(module._bespoke_get_outline_json()));
}
