/** The Settings panel's Appearance rows: the colour theme and how much the cables show. Both apply at once. */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  applyCableActivity,
  applyTheme,
  CABLE_ACTIVITIES,
  resolveCableActivity,
  resolveTheme,
  setStoredCableActivity,
  setStoredTheme,
  THEME_LABELS,
  THEMES,
  type CableActivity,
  type Theme,
} from '../appearance';

const CABLE_LABELS: Record<CableActivity, string> = {
  off: 'Off',
  subtle: 'Subtle',
  full: 'Full',
};

function row(text: string, control: HTMLElement): HTMLElement {
  const wrap = document.createElement('div');
  wrap.className = 'settings-row';
  const label = document.createElement('label');
  label.htmlFor = control.id;
  label.textContent = text;
  wrap.append(label, control);
  return wrap;
}

function select<T extends string>(id: string, values: readonly T[], labels: Record<T, string>, value: T): HTMLSelectElement {
  const element = document.createElement('select');
  element.id = id;
  element.className = 'renderer-select';
  for (const option of values) {
    const item = document.createElement('option');
    item.value = option;
    item.textContent = labels[option];
    element.append(item);
  }
  element.value = value;
  return element;
}

export function createAppearanceSettings(getModule: () => BespokeSynthModule | null): HTMLElement[] {
  const themeSelect = select('themeSelect', THEMES, THEME_LABELS, resolveTheme());
  themeSelect.title = 'Colour theme of the canvas';
  themeSelect.addEventListener('change', () => {
    const theme = themeSelect.value as Theme;
    setStoredTheme(theme);
    const module = getModule();
    if (module) applyTheme(module, theme);
  });

  const cableSelect = select('cableActivitySelect', CABLE_ACTIVITIES, CABLE_LABELS, resolveCableActivity());
  cableSelect.title =
    'What cables show while playing. Subtle: level, values and notes. Full: also the waveform. ' +
    'Off is used whenever the system asks for reduced motion.';
  cableSelect.addEventListener('change', () => {
    const activity = cableSelect.value as CableActivity;
    setStoredCableActivity(activity);
    const module = getModule();
    if (module) applyCableActivity(module, activity);
  });

  return [row('Theme', themeSelect), row('Cable activity', cableSelect)];
}
