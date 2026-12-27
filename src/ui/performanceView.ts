/**
 * The performance view: a page over the whole app with only what a live set needs - the pinned
 * controls, the macro knobs, the snapshot slots, the transport and a meter. The patch keeps the
 * pins and slots; while the page is open the canvas is locked and the rest of the app is inert, so
 * nothing gets rewired on stage. See docs/wasm/live-instrument.md.
 */

import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readOutline, type OutlineControl, type OutlineModule } from '../app/outline';
import {
  SCENE_COLORS,
  formatPosition,
  meterLevel,
  readPerformance,
  slotLabel,
  type PerformanceState,
  type SceneBank,
} from '../app/performance';
import { ScreenWakeLock } from '../app/wakeLock';
import { wasmMalloc, withCStrings } from '../app/wasmStrings';
import { createPerformanceKnob, onPress, type PerformanceKnob } from './performanceKnob';

const POLL_MS = 50;
const METER_SAMPLES = 2048;

export interface PerformanceViewOptions {
  getModule: () => BespokeSynthModule | null;
  play: () => void;
  stop: () => void;
  notify: (message: string) => void;
  /** Rest of the app, made inert while the page is open. */
  app: HTMLElement;
}

export interface PerformanceViewHandle {
  isOpen(): boolean;
  /** `returnFocus` gets the focus back when the page closes. */
  open(returnFocus?: HTMLElement | null): void;
  close(): void;
  toggle(): void;
  dispose(): void;
}

function button(label: string, className: string, onClick: () => void): HTMLButtonElement {
  const element = document.createElement('button');
  element.type = 'button';
  element.className = `perf-btn ${className}`.trim();
  element.textContent = label;
  onPress(element, onClick);
  return element;
}

function heading(text: string): HTMLElement {
  const element = document.createElement('h2');
  element.textContent = text;
  return element;
}

/** P opens and closes the page, unless the key is being typed somewhere. */
function isTypingTarget(target: EventTarget | null): boolean {
  return target instanceof Element && target.closest('input, textarea, select, [contenteditable]') !== null;
}

export function setupPerformanceView(options: PerformanceViewOptions): PerformanceViewHandle {
  const { getModule } = options;
  const wakeLock = new ScreenWakeLock();

  const view = document.createElement('div');
  view.id = 'performanceView';
  view.className = 'perf-view';
  view.setAttribute('role', 'dialog');
  view.setAttribute('aria-modal', 'true');
  view.setAttribute('aria-label', 'Performance view');
  view.tabIndex = -1;
  view.hidden = true;

  // --- Bar: transport, position, meter, arrange, full screen, close ---
  const bar = document.createElement('div');
  bar.className = 'perf-bar';
  const playButton = button('Play', 'perf-btn--play', () => {
    if (getModule()?._bespoke_is_transport_playing() === 1) options.stop();
    else options.play();
  });
  playButton.id = 'perfPlayBtn';
  const position = document.createElement('span');
  position.className = 'perf-position';
  const tempo = document.createElement('span');
  tempo.className = 'perf-tempo';
  const meter = document.createElement('div');
  meter.className = 'perf-meter';
  meter.setAttribute('role', 'meter');
  meter.setAttribute('aria-label', 'Output level');
  meter.setAttribute('aria-valuemin', '-60');
  meter.setAttribute('aria-valuemax', '0');
  const arrangeButton = button('Arrange', '', () => {
    arranging = !arranging;
    refresh(true);
  });
  arrangeButton.id = 'perfArrangeBtn';
  const fullscreenButton = button('Full screen', '', () => {
    const change = document.fullscreenElement
      ? document.exitFullscreen()
      : document.documentElement.requestFullscreen({ navigationUI: 'hide' });
    change.catch(() => options.notify('The browser refused full screen'));
  });
  fullscreenButton.hidden = !document.fullscreenEnabled;
  const closeButton = button('Close', '', () => close());
  closeButton.id = 'perfCloseBtn';
  bar.append(playButton, position, tempo, meter, arrangeButton, fullscreenButton, closeButton);

  const body = document.createElement('div');
  body.className = 'perf-body';
  view.append(bar, body);
  document.body.append(view);

  let returnTo: HTMLElement | null = null;
  let timer: number | null = null;
  let meterBuffer = 0;
  let arranging = false;
  /** Snapshots modules whose next tapped slot is stored, not recalled. */
  const storing = new Set<number>();
  let modules: OutlineModule[] = [];
  let seenGeneration = -1;
  let builtShape = '';
  let knobs: Array<{ module: number; control: string; knob: PerformanceKnob }> = [];
  let updateScenes: Array<(state: PerformanceState) => void> = [];

  const findControl = (id: number, name: string): { owner: OutlineModule; control: OutlineControl } | null => {
    const owner = modules.find((m) => m.id === id);
    const control = owner?.controls.find((c) => c.name === name);
    return owner && control ? { owner, control } : null;
  };

  /** Runs an edit on the patch and shows what became of it. */
  const edit = (change: (module: BespokeSynthModule) => void): void => {
    const module = getModule();
    if (!module) return;
    change(module);
    refresh(false);
  };

  const addKnob = (parent: HTMLElement, id: number, control: OutlineControl, caption: string): void => {
    const knob = createPerformanceKnob(control, caption, (value) => {
      const module = getModule();
      if (module) withCStrings(module, [control.name], (ptr) => module._bespoke_set_control_value(id, ptr, value));
    });
    knobs.push({ module: id, control: control.name, knob });
    parent.append(knob.element);
  };

  const setPinned = (id: number, name: string, pinned: boolean): void => {
    edit((module) => {
      const done = withCStrings(module, [name], (ptr) => module._bespoke_set_pinned(id, ptr, pinned ? 1 : 0));
      if (done !== 1) options.notify('The performance view is full: remove a control first');
    });
  };

  // --- Pinned controls ---

  const buildArrangeTile = (state: PerformanceState, index: number, caption: string): HTMLElement => {
    const pin = state.pins[index];
    const tile = document.createElement('div');
    tile.className = 'perf-tile';
    tile.dataset.pin = String(index);
    const name = document.createElement('span');
    name.className = 'perf-knob__name perf-tile__grip';
    name.textContent = caption;
    const actions = document.createElement('div');
    actions.className = 'perf-tile__actions';
    const act = (glyph: string, label: string, disabled: boolean, change: (m: BespokeSynthModule) => void): void => {
      const element = button(glyph, 'perf-btn--small', () => edit(change));
      element.setAttribute('aria-label', `${label}: ${caption}`);
      element.dataset.focus = `${pin.module}:${pin.control}:${label}`;
      element.disabled = disabled;
      actions.append(element);
    };
    act('←', 'Move earlier', index === 0, (m) => m._bespoke_move_pin(index, index - 1));
    act('→', 'Move later', index === state.pins.length - 1, (m) => m._bespoke_move_pin(index, index + 1));
    act(pin.wide ? 'Narrow' : 'Wide', pin.wide ? 'Narrow' : 'Wide', false, (m) =>
      m._bespoke_set_pin_wide(index, pin.wide ? 0 : 1),
    );
    const remove = button('Unpin', 'perf-btn--small', () => setPinned(pin.module, pin.control, false));
    remove.setAttribute('aria-label', `Unpin: ${caption}`);
    actions.append(remove);
    tile.append(name, actions);

    // Dragging a tile by its name drops it where another one is.
    const tileUnder = (event: PointerEvent): HTMLElement | null => {
      const under = document.elementFromPoint(event.clientX, event.clientY);
      return under?.closest<HTMLElement>('.perf-tile') ?? null;
    };
    const mark = (target: HTMLElement | null): void => {
      for (const other of view.querySelectorAll('.perf-tile--target')) other.classList.remove('perf-tile--target');
      if (target && target !== tile) target.classList.add('perf-tile--target');
    };
    let dragging = -1;
    name.addEventListener('pointerdown', (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      name.setPointerCapture(event.pointerId);
      dragging = event.pointerId;
    });
    name.addEventListener('pointermove', (event) => {
      if (event.pointerId === dragging) mark(tileUnder(event));
    });
    name.addEventListener('pointerup', (event) => {
      if (event.pointerId !== dragging) return;
      dragging = -1;
      mark(null);
      const to = Number(tileUnder(event)?.dataset.pin ?? index);
      if (to !== index) edit((m) => m._bespoke_move_pin(index, to));
    });
    name.addEventListener('pointercancel', () => {
      dragging = -1;
      mark(null);
    });
    return tile;
  };

  const buildPinPicker = (state: PerformanceState): HTMLElement => {
    const row = document.createElement('div');
    row.className = 'perf-row';
    const label = document.createElement('label');
    label.textContent = 'Pin a control';
    label.htmlFor = 'perfPinPicker';
    const select = document.createElement('select');
    select.id = 'perfPinPicker';
    const pinned = new Set(state.pins.map((pin) => `${pin.module}:${pin.control}`));
    for (const module of modules) {
      const group = document.createElement('optgroup');
      group.label = `${module.name} (${module.type} ${module.id})`;
      for (const control of module.controls) {
        const key = `${module.id}:${control.name}`;
        if (!pinned.has(key)) group.append(new Option(control.label, key));
      }
      if (group.childElementCount > 0) select.append(group);
    }
    const add = button('Pin', '', () => {
      const [id, name] = select.value.split(':');
      if (name) setPinned(Number(id), name, true);
    });
    add.dataset.focus = 'pin-picker';
    row.append(label, select, add);
    return row;
  };

  const buildPins = (state: PerformanceState): HTMLElement => {
    const section = document.createElement('section');
    section.append(heading('Controls'));
    const grid = document.createElement('div');
    grid.className = 'perf-grid';
    state.pins.forEach((pin, index) => {
      const found = findControl(pin.module, pin.control);
      if (!found) return;
      const caption = `${found.owner.name} ${found.control.label}`;
      if (arranging) grid.append(buildArrangeTile(state, index, caption));
      else addKnob(grid, pin.module, found.control, caption);
      if (pin.wide) grid.lastElementChild?.classList.add('perf-wide');
    });
    section.append(grid);
    if (arranging) {
      section.append(buildPinPicker(state));
    } else if (state.pins.length === 0) {
      const hint = document.createElement('p');
      hint.textContent = 'Nothing is pinned. Right-click a control on the canvas and choose Pin to performance, or press Arrange.';
      section.append(hint);
    }
    return section;
  };

  const buildMacros = (): HTMLElement[] =>
    modules
      .filter((module) => module.type === 'macro')
      .map((module) => {
        const section = document.createElement('section');
        section.append(heading(module.name));
        const grid = document.createElement('div');
        grid.className = 'perf-grid perf-grid--macros';
        for (const control of module.controls) addKnob(grid, module.id, control, control.label);
        section.append(grid);
        return section;
      });

  // --- Snapshot slots ---

  const buildSlotEditor = (bank: SceneBank, index: number): HTMLElement => {
    const slot = bank.slots[index];
    const tile = document.createElement('div');
    tile.className = 'perf-tile';
    tile.style.setProperty('--slot', slot.color);
    const label = slotLabel(slot, index);
    const focusKey = (what: string): string => `slot:${bank.id}:${index}:${what}`;

    const name = document.createElement('input');
    name.type = 'text';
    name.maxLength = 32;
    name.value = slot.name;
    name.placeholder = `Slot ${index + 1}`;
    name.setAttribute('aria-label', `Name of slot ${index + 1}`);
    name.dataset.focus = focusKey('name');
    name.addEventListener('change', () => {
      edit((m) => withCStrings(m, [name.value], (ptr) => m._bespoke_scene_set_name(bank.id, index, ptr)));
    });
    name.addEventListener('keydown', (event) => {
      if (event.key === 'Enter') name.blur();
      event.stopPropagation();
    });

    const actions = document.createElement('div');
    actions.className = 'perf-tile__actions';
    const act = (text: string, what: string, disabled: boolean, change: (m: BespokeSynthModule) => void): void => {
      const element = button(text, 'perf-btn--small', () => edit(change));
      element.setAttribute('aria-label', `${what}: ${label}`);
      element.dataset.focus = focusKey(what);
      element.disabled = disabled;
      actions.append(element);
    };
    const free = bank.slots.findIndex((other) => !other.filled);
    const capture = slot.filled ? 'Overwrite' : 'Capture';
    act(capture, capture, false, (m) => m._bespoke_scene_capture(bank.id, index));
    act('Colour', 'Colour', false, (m) =>
      m._bespoke_scene_set_color(bank.id, index, (slot.colorIndex + 1) % SCENE_COLORS),
    );
    act('Copy', 'Copy to the next free slot', !slot.filled || free < 0, (m) =>
      m._bespoke_scene_copy(bank.id, index, free),
    );
    act('Clear', 'Clear', !slot.filled, (m) => m._bespoke_scene_clear(bank.id, index));
    tile.append(name, actions);
    return tile;
  };

  const pressSlot = (bank: SceneBank, index: number): void => {
    if (storing.has(bank.id)) {
      storing.delete(bank.id);
      edit((m) => m._bespoke_scene_capture(bank.id, index));
    } else {
      edit((m) => m._bespoke_scene_recall(bank.id, index));
    }
  };

  const buildScenes = (bank: SceneBank): HTMLElement => {
    const section = document.createElement('section');
    const owner = modules.find((module) => module.id === bank.id);
    section.append(heading(owner?.name ?? 'snapshots'));
    const grid = document.createElement('div');
    grid.className = arranging ? 'perf-grid perf-grid--editors' : 'perf-grid perf-grid--slots';
    section.append(grid);

    if (arranging) {
      bank.slots.forEach((_, index) => grid.append(buildSlotEditor(bank, index)));
      if (bank.leftOut.length > 0) {
        const note = document.createElement('p');
        note.textContent = `Slots do not hold these, because changing them rebuilds the sound: ${bank.leftOut.join(', ')}.`;
        section.append(note);
      }
      return section;
    }

    const slots = new Map<number, HTMLButtonElement>();
    bank.slots.forEach((slot, index) => {
      if (!slot.filled && !storing.has(bank.id)) return;
      const element = button(slotLabel(slot, index), 'perf-slot', () => pressSlot(bank, index));
      element.dataset.slot = String(index);
      element.dataset.focus = `slot:${bank.id}:${index}`;
      element.style.setProperty('--slot', slot.color);
      element.classList.toggle('perf-slot--empty', !slot.filled);
      slots.set(index, element);
      grid.append(element);
    });
    const store = button(storing.has(bank.id) ? 'Pick a slot to store in' : 'Store', 'perf-slot perf-slot--store', () => {
      if (!storing.delete(bank.id)) storing.add(bank.id);
      refresh(true);
    });
    store.dataset.focus = `store:${bank.id}`;
    store.setAttribute('aria-pressed', String(storing.has(bank.id)));
    grid.append(store);

    updateScenes.push((state) => {
      const now = state.scenes.find((scene) => scene.id === bank.id);
      if (!now) return;
      for (const [index, element] of slots) {
        element.setAttribute('aria-pressed', String(now.active === index));
        element.classList.toggle('perf-slot--pending', now.pending === index);
        element.style.setProperty('--progress', String(now.active === index ? now.progress : 0));
      }
    });
    return section;
  };

  // --- Keeping up with the patch ---

  /** Everything that decides which elements exist; values are updated in place. */
  const shapeOf = (state: PerformanceState): string =>
    JSON.stringify([
      arranging,
      [...storing],
      state.pins,
      state.scenes.map((bank) => [bank.id, bank.slots, bank.leftOut]),
      modules.map((m) => [m.id, m.name, m.controls.map((c) => [c.name, c.min, c.max, c.label])]),
    ]);

  const rebuild = (state: PerformanceState): void => {
    const active = document.activeElement;
    const focused = active instanceof HTMLElement && body.contains(active) ? active.dataset.focus : undefined;
    const hadFocus = view.contains(active);
    knobs = [];
    updateScenes = [];
    body.classList.toggle('perf-body--arranging', arranging);
    const scenes = state.scenes.map(buildScenes);
    const pins = buildPins(state);
    // On stage the slots come first; arranging, the short list does.
    body.replaceChildren(...(arranging ? [pins, ...scenes] : [...scenes, pins, ...buildMacros()]));
    arrangeButton.setAttribute('aria-pressed', String(arranging));
    arrangeButton.textContent = arranging ? 'Done' : 'Arrange';
    const again = focused ? body.querySelector<HTMLElement>(`[data-focus="${CSS.escape(focused)}"]`) : null;
    if (again) again.focus();
    else if (hadFocus && !view.contains(document.activeElement)) view.focus();
  };

  function refresh(force: boolean): void {
    const module = getModule();
    if (!module || view.hidden) return;
    const generation = module._bespoke_get_edit_generation();
    const changed = generation !== seenGeneration;
    if (changed) {
      seenGeneration = generation;
      modules = readOutline(module);
    }
    const state = readPerformance(module);
    if (changed || force) {
      const shape = shapeOf(state);
      if (shape !== builtShape) {
        builtShape = shape;
        rebuild(state);
      }
      for (const { module: id, control, knob } of knobs) {
        const found = findControl(id, control);
        if (found) knob.update(found.control.value);
      }
      const transport = modules.find((m) => m.type === 'transport');
      const bpm = transport?.controls.find((c) => c.name === 'bpm')?.value;
      tempo.textContent = bpm === undefined ? '' : `${Math.round(bpm * 10) / 10} BPM`;
    }
    for (const update of updateScenes) update(state);
  }

  const showMeter = (module: BespokeSynthModule, playing: boolean): void => {
    let peak = 0;
    if (playing) {
      if (meterBuffer === 0) meterBuffer = wasmMalloc(module, METER_SAMPLES * 4);
      const count = module._bespoke_copy_output_waveform(meterBuffer, METER_SAMPLES);
      const samples = module.HEAPF32.subarray(meterBuffer >> 2, (meterBuffer >> 2) + count);
      for (const sample of samples) peak = Math.max(peak, Math.abs(sample));
    }
    const level = meterLevel(peak);
    meter.style.setProperty('--level', String(level));
    meter.classList.toggle('perf-meter--hot', peak >= 0.98);
    meter.setAttribute('aria-valuenow', String(Math.round(level * 60 - 60)));
  };

  const tick = (): void => {
    const module = getModule();
    if (!module || document.hidden) return;
    refresh(false);
    const playing = module._bespoke_is_transport_playing() === 1;
    const label = playing ? 'Stop' : 'Play';
    if (playButton.textContent !== label) {
      playButton.textContent = label;
      playButton.classList.toggle('perf-btn--playing', playing);
    }
    position.textContent = formatPosition(playing ? module._bespoke_get_transport_beat() : 0);
    showMeter(module, playing);
    wakeLock.setWanted(playing);
  };

  // --- Opening and closing ---

  function open(returnFocus?: HTMLElement | null): void {
    const module = getModule();
    if (!module || !view.hidden) return;
    const active = document.activeElement;
    returnTo = returnFocus ?? (active instanceof HTMLElement && active !== document.body ? active : null);
    module._bespoke_set_canvas_locked(1);
    options.app.inert = true;
    view.hidden = false;
    seenGeneration = -1;
    builtShape = '';
    refresh(true);
    tick();
    timer = window.setInterval(tick, POLL_MS);
    view.focus();
  }

  function close(): void {
    if (view.hidden) return;
    view.hidden = true;
    if (timer !== null) window.clearInterval(timer);
    timer = null;
    arranging = false;
    storing.clear();
    wakeLock.setWanted(false);
    options.app.inert = false;
    const module = getModule();
    module?._bespoke_set_canvas_locked(0);
    if (meterBuffer !== 0) module?._free(meterBuffer);
    meterBuffer = 0;
    returnTo?.focus();
    returnTo = null;
  }

  const handle: PerformanceViewHandle = {
    isOpen: () => !view.hidden,
    open,
    close,
    toggle: () => (view.hidden ? open() : close()),
    dispose: () => {
      close();
      document.removeEventListener('keydown', onKey);
      document.removeEventListener('visibilitychange', onVisibility);
    },
  };

  function onKey(event: KeyboardEvent): void {
    if (event.ctrlKey || event.metaKey || event.altKey || event.shiftKey) return;
    if (event.key === 'Escape' && !view.hidden) {
      close();
    } else if (event.code === 'KeyP' && !isTypingTarget(event.target)) {
      // A modal dialog is above the page, and a text field on the canvas is being typed in.
      if (document.querySelector('dialog[open]') || getModule()?._bespoke_is_text_entry_active() === 1) return;
      if (!event.repeat) handle.toggle();
    } else {
      return;
    }
    event.preventDefault();
    event.stopImmediatePropagation();
  }
  const onVisibility = (): void => wakeLock.update();
  document.addEventListener('keydown', onKey);
  document.addEventListener('visibilitychange', onVisibility);

  return handle;
}
