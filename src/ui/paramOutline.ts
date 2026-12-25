/**
 * The patch as real form controls, for the keyboard and screen readers: the canvas draws its knobs
 * itself, so this lists every module with a range or select per ParamDescriptor. It is out of
 * sight until something in it has focus, then shows as a panel over the canvas. Values are written
 * through the canvas (setModuleControlValue), so undo, saving and MIDI-learned state behave as for
 * a knob.
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readOutline, type OutlineControl, type OutlineModule } from '../app/outline';
import { withCStrings } from '../app/wasmStrings';
import { controlFromPosition, formatValue, positionFromControl, sliderSteps } from './paramScale';
import { keepKeysLocal } from './popups';

const POLL_MS = 300;

function isToggle(control: OutlineControl): boolean {
  return control.integer && control.choices.length === 0 && control.min === 0 && control.max === 1;
}

function options(control: OutlineControl): Array<[value: number, label: string]> {
  if (isToggle(control)) return [[0, 'Off'], [1, 'On']];
  return control.choices.map((label, index) => [control.min + index, label]);
}

/** Everything that decides which elements exist; values are updated in place. */
function shape(modules: readonly OutlineModule[]): string {
  return JSON.stringify(
    modules.map((m) => [m.id, m.name, m.type, m.controls.map((c) => [c.name, c.label, c.min, c.max, c.choices])]),
  );
}

export function setupParamOutline(container: HTMLElement, getModule: () => BespokeSynthModule | null): void {
  const nav = document.createElement('nav');
  nav.id = 'paramOutline';
  nav.className = 'param-outline';
  nav.setAttribute('aria-labelledby', 'paramOutlineTitle');
  const title = document.createElement('h2');
  title.id = 'paramOutlineTitle';
  title.textContent = 'Modules and controls';
  const list = document.createElement('div');
  nav.append(title, list);
  container.append(nav);
  // Arrows and Escape belong to the focused control, not to canvas commands.
  keepKeysLocal(nav, 'controls');

  nav.addEventListener('keydown', (event) => {
    if (!(event.ctrlKey || event.metaKey) || event.key.toLowerCase() !== 'z') return;
    // The global handler leaves keys from inputs alone, so undo is offered here.
    event.preventDefault();
    event.stopPropagation();
    if (event.shiftKey) getModule()?._bespoke_redo();
    else getModule()?._bespoke_undo();
    refresh();
  });

  let builtShape = '';
  let seenGeneration = -1;
  const open = new Set<number>();
  const updaters = new Map<string, (value: number) => void>();

  const write = (moduleId: number, name: string, value: number): void => {
    const module = getModule();
    if (!module) return;
    withCStrings(module, [name], (ptr) => module._bespoke_set_control_value(moduleId, ptr, value));
  };

  const buildControl = (moduleId: number, control: OutlineControl): HTMLElement => {
    const key = `${moduleId}:${control.name}`;
    const row = document.createElement('div');
    row.className = 'param-outline__row';
    const label = document.createElement('label');
    label.textContent = control.label;
    label.htmlFor = `param-${moduleId}-${control.name}`;
    row.append(label);

    if (control.choices.length > 0 || isToggle(control)) {
      const select = document.createElement('select');
      select.id = label.htmlFor;
      select.dataset.key = key;
      for (const [value, text] of options(control)) select.add(new Option(text, String(value)));
      select.addEventListener('change', () => write(moduleId, control.name, Number(select.value)));
      const update = (value: number) => {
        select.value = String(Math.round(value));
      };
      update(control.value);
      updaters.set(key, update);
      row.append(select);
      return row;
    }

    const range = document.createElement('input');
    range.type = 'range';
    range.id = label.htmlFor;
    range.dataset.key = key;
    range.min = '0';
    range.max = String(sliderSteps(control));
    range.step = '1';
    const output = document.createElement('output');
    output.htmlFor.add(range.id);
    // Read by the range itself (aria-valuetext); announcing it twice would talk over the user.
    output.setAttribute('aria-hidden', 'true');
    const show = (value: number) => {
      output.textContent = formatValue(control, value);
      range.setAttribute('aria-valuetext', output.textContent);
    };
    const update = (value: number) => {
      range.value = String(positionFromControl(control, value));
      show(value);
    };
    range.addEventListener('input', () => {
      const value = controlFromPosition(control, Number(range.value));
      write(moduleId, control.name, value);
      show(value);
    });
    update(control.value);
    updaters.set(key, update);
    row.append(range, output);
    return row;
  };

  const build = (modules: readonly OutlineModule[]): void => {
    const focused = document.activeElement instanceof HTMLElement && nav.contains(document.activeElement)
      ? document.activeElement.dataset.key
      : undefined;
    updaters.clear();
    const present = new Set(modules.map((m) => m.id));
    for (const id of open) if (!present.has(id)) open.delete(id);

    const nodes = modules.map((entry) => {
      const details = document.createElement('details');
      details.open = open.has(entry.id);
      const summary = document.createElement('summary');
      summary.textContent = `${entry.name} (${entry.type} ${entry.id})`;
      summary.dataset.key = `module:${entry.id}`;
      details.append(summary);
      if (entry.controls.length === 0) {
        const none = document.createElement('p');
        none.textContent = 'No controls';
        details.append(none);
      }
      for (const control of entry.controls) details.append(buildControl(entry.id, control));
      details.addEventListener('toggle', () => {
        if (details.open) open.add(entry.id);
        else open.delete(entry.id);
      });
      return details;
    });
    if (nodes.length === 0) {
      const empty = document.createElement('p');
      empty.textContent = 'The patch has no modules.';
      list.replaceChildren(empty);
    } else {
      list.replaceChildren(...nodes);
    }
    if (focused) {
      const again = list.querySelector<HTMLElement>(`[data-key="${CSS.escape(focused)}"]`);
      // The focused module is gone: stay in the outline rather than dropping focus to the page.
      (again ?? list.querySelector<HTMLElement>('summary'))?.focus();
    }
  };

  /** Rebuilds or updates, only when something saved with the patch changed. */
  const refresh = (): void => {
    const module = getModule();
    if (!module) return;
    const generation = module._bespoke_get_edit_generation();
    if (generation === seenGeneration) return;
    seenGeneration = generation;
    const modules = readOutline(module);
    const next = shape(modules);
    if (next !== builtShape) {
      builtShape = next;
      build(modules);
      return;
    }
    for (const entry of modules) {
      for (const control of entry.controls) updaters.get(`${entry.id}:${control.name}`)?.(control.value);
    }
  };

  nav.addEventListener('focusin', refresh);
  window.setInterval(() => {
    if (!document.hidden) refresh();
  }, POLL_MS);
}
