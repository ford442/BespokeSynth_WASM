import type { LiveInstrument } from '../app/liveInstrument';
import { TouchKeys, type TouchPointer } from '../mpe/touchKeys';

const STORAGE_KEY = 'bespokesynth.touchKeyboard';

export interface TouchKeyboardHandle {
  isOpen(): boolean;
  setOpen(open: boolean): void;
  onChange(listener: (open: boolean) => void): void;
}

function button(label: string, title: string, onClick: () => void): HTMLButtonElement {
  const el = document.createElement('button');
  el.type = 'button';
  el.className = 'btn touch-keyboard-btn';
  el.textContent = label;
  el.title = title;
  el.setAttribute('aria-label', title);
  el.addEventListener('click', onClick);
  return el;
}

function readOpen(): boolean {
  try {
    return window.localStorage.getItem(STORAGE_KEY) === '1';
  } catch {
    return false;
  }
}

/**
 * The on-screen keyboard over the bottom of the canvas, for fingers, pens and the mouse. It shares
 * the QWERTY piano's octave and velocity; TouchKeys turns its pointers into notes with expression.
 */
export function setupTouchKeyboard(container: Element, live: LiveInstrument): TouchKeyboardHandle {
  const touch = new TouchKeys(live.gestures, () => {
    const { octave, velocity, channel } = live.piano.getState();
    return { basePitch: (octave + 1) * 12, velocity, channel };
  });
  const listeners = new Set<(open: boolean) => void>();

  const panel = document.createElement('div');
  panel.id = 'touchKeyboard';
  panel.className = 'touch-keyboard';
  panel.setAttribute('role', 'group');
  panel.setAttribute('aria-label', 'On-screen keyboard');

  const octaveLabel = document.createElement('span');
  octaveLabel.className = 'touch-keyboard-octave';
  octaveLabel.setAttribute('aria-live', 'polite');
  const hint = document.createElement('span');
  hint.className = 'touch-keyboard-hint';
  hint.textContent = 'Press: pressure · up the key: slide · sideways: bend';

  const keys = document.createElement('div');
  keys.className = 'touch-keyboard-keys';
  const keyElements = touch.keys.map((key) => {
    const el = document.createElement('div');
    el.className = key.black ? 'touch-key touch-key--black' : 'touch-key';
    el.dataset.offset = String(key.offset);
    el.style.left = `${key.x * 100}%`;
    el.style.width = `${key.width * 100}%`;
    el.style.height = `${key.height * 100}%`;
    return el;
  });
  keys.append(...keyElements);

  const basePitch = () => (live.piano.getState().octave + 1) * 12;
  const render = () => {
    const held = new Set(touch.heldPitches());
    const base = basePitch();
    octaveLabel.textContent = `C${live.piano.getState().octave}`;
    keyElements.forEach((el, i) => el.classList.toggle('held', held.has(base + touch.keys[i].offset)));
  };

  const pointerOf = (e: PointerEvent): TouchPointer => {
    const rect = keys.getBoundingClientRect();
    return {
      id: e.pointerId,
      type: e.pointerType,
      x: (e.clientX - rect.left) / Math.max(1, rect.width),
      y: (e.clientY - rect.top) / Math.max(1, rect.height),
      pressure: e.pressure,
      time: e.timeStamp,
    };
  };
  keys.addEventListener('pointerdown', (e) => {
    if (e.pointerType === 'mouse' && e.button !== 0) return;
    e.preventDefault();
    try {
      keys.setPointerCapture(e.pointerId);
    } catch {
      // Synthetic events have no capturable pointer.
    }
    if (touch.down(pointerOf(e))) render();
  });
  keys.addEventListener('pointermove', (e) => touch.move(pointerOf(e)));
  const release = (e: PointerEvent) => {
    touch.up(e.pointerId, e.timeStamp);
    render();
  };
  keys.addEventListener('pointerup', release);
  keys.addEventListener('pointercancel', release);
  keys.addEventListener('lostpointercapture', release);
  keys.addEventListener('contextmenu', (e) => e.preventDefault());
  const releaseAll = () => {
    touch.releaseAll();
    render();
  };
  window.addEventListener('blur', releaseAll);

  const handle: TouchKeyboardHandle = {
    isOpen: () => !panel.hidden,
    setOpen(open) {
      if (!open) releaseAll();
      panel.hidden = !open;
      try {
        window.localStorage.setItem(STORAGE_KEY, open ? '1' : '0');
      } catch {
        // Storage blocked: the panel just does not come back after a reload.
      }
      listeners.forEach((listener) => listener(open));
    },
    onChange(listener) {
      listeners.add(listener);
    },
  };

  const bar = document.createElement('div');
  bar.className = 'touch-keyboard-bar';
  bar.append(
    button('−', 'Octave down', () => live.piano.shiftOctave(-1)),
    octaveLabel,
    button('+', 'Octave up', () => live.piano.shiftOctave(1)),
    hint,
    button('×', 'Close the on-screen keyboard', () => handle.setOpen(false)),
  );
  panel.append(bar, keys);
  panel.hidden = !readOpen();
  live.onPianoChange(render);
  render();
  container.appendChild(panel);
  return handle;
}
