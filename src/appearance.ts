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

/** In the order of the C++ ThemePreset enum. */
export const THEMES = ['dark', 'classic', 'contrast'] as const;
export type Theme = (typeof THEMES)[number];

export const THEME_LABELS: Record<Theme, string> = {
  dark: 'Dark',
  classic: 'Classic Bespoke',
  contrast: 'High contrast',
};

const THEME_KEY = 'bespokesynth.theme';

function parseTheme(value: string | null | undefined): Theme | null {
  const name = value?.toLowerCase();
  return THEMES.find((theme) => theme === name) ?? null;
}

/** `?theme=dark|classic|contrast` wins over the stored choice; the default is Dark. */
export function resolveTheme(
  search: string = typeof window === 'undefined' ? '' : window.location.search,
  storage: Pick<Storage, 'getItem'> | null = safeStorage(),
): Theme {
  const explicit = parseTheme(new URLSearchParams(search).get('theme'));
  if (explicit) return explicit;
  try {
    return parseTheme(storage?.getItem(THEME_KEY)) ?? 'dark';
  } catch {
    return 'dark';
  }
}

export function setStoredTheme(theme: Theme, storage: Pick<Storage, 'setItem'> | null = safeStorage()): void {
  try {
    storage?.setItem(THEME_KEY, theme);
  } catch {
    // Storage may be disabled in hardened browsers.
  }
}

export function applyTheme(module: BespokeSynthModule, theme: Theme): void {
  module._bespoke_set_theme(THEMES.indexOf(theme));
}
