/**
 * How MPE is set up on this computer: which zones MIDI input is read as, and whether MIDI output is
 * MPE. It describes the hardware on the desk, so it lives in localStorage, not in the patch.
 */

/** Member channels of each zone (0: no zone). Lower: master channel 1, upper: master channel 16. */
export interface MpeZones {
  lower: number;
  upper: number;
}

/**
 * `auto`: the zones the controller announces with an MPE Configuration Message (none until it
 * does). The others are for controllers that send none, or whose message came before the page did.
 */
export type MpeInputMode = 'auto' | 'off' | 'lower' | 'upper' | 'both';

export const MPE_INPUT_MODES: readonly MpeInputMode[] = ['auto', 'off', 'lower', 'upper', 'both'];

/** The MPE specification's defaults, set again by every configuration message. */
export const DEFAULT_MEMBER_BEND_RANGE = 48;
export const DEFAULT_MASTER_BEND_RANGE = 2;
export const MAX_BEND_RANGE = 96;

export interface MpeSettings {
  input: MpeInputMode;
  /** Member-channel bend range in semitones; 0 follows the controller (RPN 0, 48 until it says). */
  bendRange: number;
  output: boolean;
}

export const DEFAULT_MPE_SETTINGS: Readonly<MpeSettings> = Object.freeze({ input: 'auto', bendRange: 0, output: false });

/** The zones a manual mode stands for; null in `auto`, where the controller decides. */
export function manualZones(mode: MpeInputMode): MpeZones | null {
  switch (mode) {
    case 'lower':
      return { lower: 15, upper: 0 };
    case 'upper':
      return { lower: 0, upper: 15 };
    case 'both':
      return { lower: 7, upper: 7 };
    case 'off':
      return { lower: 0, upper: 0 };
    default:
      return null;
  }
}

const STORAGE_KEY = 'bespokesynth.mpe';

export function sanitizeMpeSettings(value: unknown): MpeSettings {
  const raw = (typeof value === 'object' && value !== null ? value : {}) as Partial<Record<keyof MpeSettings, unknown>>;
  const bend = typeof raw.bendRange === 'number' && Number.isFinite(raw.bendRange) ? Math.round(raw.bendRange) : 0;
  return {
    input: MPE_INPUT_MODES.find((mode) => mode === raw.input) ?? DEFAULT_MPE_SETTINGS.input,
    bendRange: Math.min(MAX_BEND_RANGE, Math.max(0, bend)),
    output: raw.output === true,
  };
}

export function loadMpeSettings(): MpeSettings {
  try {
    return sanitizeMpeSettings(JSON.parse(window.localStorage.getItem(STORAGE_KEY) ?? 'null'));
  } catch {
    return { ...DEFAULT_MPE_SETTINGS }; // storage blocked, or not our JSON
  }
}

export function saveMpeSettings(settings: MpeSettings): void {
  try {
    window.localStorage.setItem(STORAGE_KEY, JSON.stringify(settings));
  } catch {
    // Storage blocked: the setting lasts as long as the page.
  }
}
