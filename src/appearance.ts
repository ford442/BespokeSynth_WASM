/**
 * How the canvas looks: how much of the signal the cables show, and the colour theme. The
 * Settings panel stores both; `?cables=` and `?theme=` override them for one page.
 *
 * Cable activity: Off draws plain cables; Subtle sets their width and brightness from the level
 * and shows modulation values and notes as dots; Full also draws each audio cable's waveform.
 * `prefers-reduced-motion` shows Off whatever is stored (the C++ side applies it).
 */

import type { BespokeSynthModule } from '../wasm/types/bespoke-synth';

export const CABLE_ACTIVITIES = ['off', 'subtle', 'full'] as const;
export type CableActivity = (typeof CABLE_ACTIVITIES)[number];

const CABLES_KEY = 'bespokesynth.cables';

function safeStorage(): Storage | null {
  try {
    return typeof window === 'undefined' ? null : window.localStorage;
  } catch {
    return null;
  }
}

function parseCableActivity(value: string | null | undefined): CableActivity | null {
  const name = value?.toLowerCase();
  return CABLE_ACTIVITIES.find((activity) => activity === name) ?? null;
}

/** `?cables=off|subtle|full` wins over the stored choice; the default is Full. */
export function resolveCableActivity(
  search: string = typeof window === 'undefined' ? '' : window.location.search,
  storage: Pick<Storage, 'getItem'> | null = safeStorage(),
): CableActivity {
  const explicit = parseCableActivity(new URLSearchParams(search).get('cables'));
  if (explicit) return explicit;
  try {
    return parseCableActivity(storage?.getItem(CABLES_KEY)) ?? 'full';
  } catch {
    return 'full';
  }
}

export function setStoredCableActivity(
  activity: CableActivity,
  storage: Pick<Storage, 'setItem'> | null = safeStorage(),
): void {
  try {
    storage?.setItem(CABLES_KEY, activity);
  } catch {
    // Storage may be disabled in hardened browsers.
  }
}

export function applyCableActivity(module: BespokeSynthModule, activity: CableActivity): void {
  module._bespoke_set_cable_activity(CABLE_ACTIVITIES.indexOf(activity));
}
