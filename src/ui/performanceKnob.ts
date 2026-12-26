/**
 * A large control for the performance view: drag up and down anywhere on it (each finger moves its
 * own), or use the arrow keys. Moving is relative, so touching one never makes it jump. A choice
 * or short range also steps on a tap; an on/off control is a button.
 */

import type { OutlineControl } from '../app/outline';
import { controlFromPosition, formatValue, positionFromControl, sliderSteps } from './paramScale';

/** Drag for the whole range, in CSS pixels. */
const DRAG_RANGE_PX = 220;
/** Drag per step of a choice or whole number, at most. */
const DRAG_STEP_PX = 28;
const TAP_SLOP_PX = 8;
/** A whole-number control with at most this many steps also steps on a tap. */
const TAP_STEPS = 8;

export function isToggle(control: OutlineControl): boolean {
  return control.integer && control.choices.length === 0 && control.min === 0 && control.max === 1;
}

/** Slider position after dragging `up` pixels from `start` (positions of paramScale). */
export function dragPosition(control: OutlineControl, start: number, up: number): number {
  const steps = sliderSteps(control);
  const perPixel = control.integer ? Math.max(steps / DRAG_RANGE_PX, 1 / DRAG_STEP_PX) : steps / DRAG_RANGE_PX;
  return Math.min(steps, Math.max(0, start + up * perPixel));
}

export function valueText(control: OutlineControl, value: number): string {
  if (isToggle(control)) return value >= 0.5 ? 'On' : 'Off';
  const choice = control.choices.at(Math.max(0, Math.round(value - control.min)));
  return choice ?? formatValue(control, value);
}

export interface PerformanceKnob {
  element: HTMLElement;
  update(value: number): void;
}

/** Runs `action` on press, not release: nothing waits for a finger to lift. Enter and Space work too. */
export function onPress(button: HTMLButtonElement, action: () => void): void {
  button.addEventListener('pointerdown', (event) => {
    if (event.button !== 0) return;
    // Focus stays where it was, so Space keeps meaning Play and Stop after a tap.
    event.preventDefault();
    action();
  });
  button.addEventListener('mousedown', (event) => event.preventDefault());
  button.addEventListener('click', (event) => {
    if (event.detail === 0) action();
  });
}

export function createPerformanceKnob(
  control: OutlineControl,
  caption: string,
  write: (value: number) => void,
): PerformanceKnob {
  let value = control.value;
  const name = document.createElement('span');
  name.className = 'perf-knob__name';
  name.textContent = caption;
  const reading = document.createElement('span');
  reading.className = 'perf-knob__value';

  if (isToggle(control)) {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'perf-knob perf-knob--toggle';
    button.setAttribute('aria-label', caption);
    button.append(name, reading);
    const update = (next: number): void => {
      value = next;
      button.setAttribute('aria-pressed', String(next >= 0.5));
      reading.textContent = valueText(control, next);
    };
    onPress(button, () => {
      update(value >= 0.5 ? 0 : 1);
      write(value);
    });
    update(value);
    return { element: button, update };
  }

  const element = document.createElement('div');
  element.className = 'perf-knob';
  element.tabIndex = 0;
  element.setAttribute('role', 'slider');
  element.setAttribute('aria-orientation', 'vertical');
  element.setAttribute('aria-label', caption);
  element.setAttribute('aria-valuemin', '0');
  element.setAttribute('aria-valuemax', String(sliderSteps(control)));
  element.append(name, reading);

  const show = (): void => {
    const position = positionFromControl(control, value);
    element.style.setProperty('--level', String(position / sliderSteps(control)));
    element.setAttribute('aria-valuenow', String(position));
    reading.textContent = valueText(control, value);
    element.setAttribute('aria-valuetext', reading.textContent);
  };
  const set = (next: number): void => {
    if (next === value) return;
    value = next;
    show();
    write(next);
  };

  let drag: { pointer: number; y: number; start: number; moved: boolean } | null = null;
  element.addEventListener('pointerdown', (event) => {
    if (drag || event.button !== 0) return;
    event.preventDefault();
    try {
      element.setPointerCapture(event.pointerId);
    } catch {
      // Synthetic events have no capturable pointer.
    }
    drag = { pointer: event.pointerId, y: event.clientY, start: positionFromControl(control, value), moved: false };
    element.classList.add('perf-knob--held');
  });
  element.addEventListener('pointermove', (event) => {
    if (drag?.pointer !== event.pointerId) return;
    const up = drag.y - event.clientY;
    if (Math.abs(up) > TAP_SLOP_PX) drag.moved = true;
    // A choice waits for a real drag, so a tap on it is a tap.
    if (control.integer && !drag.moved) return;
    set(controlFromPosition(control, dragPosition(control, drag.start, up)));
  });
  const end = (event: PointerEvent): void => {
    if (drag?.pointer !== event.pointerId) return;
    const tapped = event.type === 'pointerup' && !drag.moved;
    drag = null;
    element.classList.remove('perf-knob--held');
    if (tapped && control.integer && control.max - control.min <= TAP_STEPS) set(value >= control.max ? control.min : value + 1);
  };
  element.addEventListener('pointerup', end);
  element.addEventListener('pointercancel', end);
  element.addEventListener('lostpointercapture', end);

  element.addEventListener('keydown', (event) => {
    if (event.ctrlKey || event.metaKey || event.altKey) return;
    const steps = sliderSteps(control);
    const page = Math.max(1, Math.round(steps / 10));
    const move = new Map([
      ['ArrowUp', 1], ['ArrowRight', 1], ['ArrowDown', -1], ['ArrowLeft', -1],
      ['PageUp', page], ['PageDown', -page], ['Home', -steps], ['End', steps],
    ]).get(event.key);
    if (move === undefined) return;
    event.preventDefault();
    event.stopPropagation();
    const position = Math.min(steps, Math.max(0, positionFromControl(control, value) + move));
    set(controlFromPosition(control, position));
  });

  show();
  return {
    element,
    // A finger on the control has the last word over a value read back from the patch.
    update: (next) => {
      if (drag || next === value) return;
      value = next;
      show();
    },
  };
}
