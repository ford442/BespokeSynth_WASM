/**
 * The patch as real form controls, for the keyboard and screen readers: the canvas draws its knobs
 * itself, so this lists every module with a range or select per ParamDescriptor. It is out of
 * sight until something in it has focus, then shows as a panel over the canvas. Values are written
 * through the canvas (setModuleControlValue), so undo, saving and MIDI-learned state behave as for
 * a knob. Step patterns and note clips open as a grid of cells (patternGrid.ts).
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readOutline, type OutlineControl, type OutlineModule } from '../app/outline';
import { readCString, withCStrings } from '../app/wasmStrings';
import { createPatternGrid, type PatternGrid } from './patternGrid';
import { ClipPattern, StepPattern, parseClip, type Pattern } from './patternModel';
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
    modules.map((m) => [
      m.id, m.name, m.type, m.controls.map((c) => [c.name, c.label, c.min, c.max, c.choices]), m.clip, m.steps.length > 0,
    ]),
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
  /** The pattern grids that are open, by module; kept when the list is rebuilt. */
  const grids = new Map<number, PatternGrid>();

  const write = (moduleId: number, name: string, value: number): void => {
    const module = getModule();
    if (!module) return;
    withCStrings(module, [name], (ptr) => module._bespoke_set_control_value(moduleId, ptr, value));
  };

  const patternOf = (entry: OutlineModule): Pattern | null => {
    if (!entry.clip) return new StepPattern(entry.steps, (name, value) => edited(() => write(entry.id, name, value)));
    const module = getModule();
    if (!module) return null;
    const text = withCStrings(module, ['clip'], (ptr) =>
      readCString(module, module._bespoke_get_module_string(entry.id, ptr)));
    const clip = parseClip(text);
    if (!clip) return null;
    return new ClipPattern(clip, (changed) => edited(() => {
      withCStrings(module, ['clip', changed], (key, value) => module._bespoke_set_module_string(entry.id, key, value));
    }));
  };

  /** An edit in a grid shows in it at once, not with the next poll. */
  const edited = (edit: () => void): void => {
    edit();
    refresh();
  };

  /** "Edit steps" / "Edit notes": the grid is made when that is opened. */
  const buildPattern = (entry: OutlineModule): HTMLElement => {
    const details = document.createElement('details');
    details.className = 'param-outline__pattern';
    const summary = document.createElement('summary');
    summary.textContent = entry.clip ? 'Edit notes' : 'Edit steps';
    summary.dataset.key = `pattern:${entry.id}`;
    details.append(summary);
    if (entry.clip) {
      const roll = document.createElement('button');
      roll.type = 'button';
      roll.className = 'param-outline__button';
      roll.textContent = 'Open the piano roll';
      roll.addEventListener('click', () => {
        // The roll is drawn on the canvas, and so are its keys.
        if (getModule()?._bespoke_open_note_editor(entry.id) === 1) document.getElementById('canvas')?.focus();
      });
      details.append(roll);
    }
    const kept = grids.get(entry.id);
    if (kept) {
      details.append(kept.element);
      details.open = true;
    }
    details.addEventListener('toggle', () => {
      if (!details.open) {
        grids.get(entry.id)?.element.remove();
        grids.delete(entry.id);
        return;
      }
      if (grids.has(entry.id)) return;
      const current = getModule();
      const now = current ? readOutline(current).find((m) => m.id === entry.id) : undefined;
      const pattern = now ? patternOf(now) : null;
      if (!pattern) return;
      const first = pattern instanceof ClipPattern ? pattern.firstRow() : 0;
      const grid = createPatternGrid(`${entry.name}, ${entry.clip ? 'notes' : 'steps'}`, pattern, first);
      grids.set(entry.id, grid);
      details.append(grid.element);
    });
    return details;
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
    const active = document.activeElement instanceof HTMLElement && nav.contains(document.activeElement)
      ? document.activeElement
      : null;
    const focused = active?.dataset.key;
    updaters.clear();
    const present = new Set(modules.map((m) => m.id));
    for (const id of open) if (!present.has(id)) open.delete(id);
    for (const id of grids.keys()) if (!present.has(id)) grids.delete(id);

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
      if (entry.clip || entry.steps.length > 0) details.append(buildPattern(entry));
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
    } else if (active && nav.contains(active)) {
      active.focus(); // a cell of a grid that was moved into the new list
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
    for (const entry of modules) {
      const grid = grids.get(entry.id);
      const pattern = grid ? patternOf(entry) : null;
      if (pattern) grid?.update(pattern);
    }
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
