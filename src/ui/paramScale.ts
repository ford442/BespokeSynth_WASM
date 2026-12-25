/** How a control's value maps to a slider position and reads out (no DOM). */

import type { OutlineControl } from '../app/outline';

type Scaled = Pick<OutlineControl, 'min' | 'max' | 'integer' | 'log'>;

/** A range this wide in ratio (frequencies, times) is unusable on a linear slider. */
const LOG_RATIO = 100;

function isLog({ min, max, integer, log }: Scaled): boolean {
  return min > 0 && max > min && (log || (!integer && max / min >= LOG_RATIO));
}

/** Arrow keys move one step; Page Up and Down about a tenth. */
export function sliderSteps(control: Scaled): number {
  if (control.integer) return Math.max(1, Math.round(control.max - control.min));
  return isLog(control) ? 1000 : 200;
}

export function positionFromControl(control: Scaled, value: number): number {
  const { min, max } = control;
  if (!(max > min)) return 0;
  const clamped = Math.min(max, Math.max(min, value));
  const fraction = isLog(control) ? Math.log(clamped / min) / Math.log(max / min) : (clamped - min) / (max - min);
  return Math.round(fraction * sliderSteps(control));
}

export function controlFromPosition(control: Scaled, position: number): number {
  const { min, max } = control;
  const fraction = Math.min(1, Math.max(0, position / sliderSteps(control)));
  const value = isLog(control) ? min * (max / min) ** fraction : min + (max - min) * fraction;
  return control.integer ? Math.round(value) : value;
}

export function formatValue(control: Scaled, value: number): string {
  if (control.integer) return String(Math.round(value));
  const size = Math.abs(value);
  return value.toFixed(size >= 100 ? 0 : size >= 10 ? 1 : 2);
}
