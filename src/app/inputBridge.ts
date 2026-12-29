import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { WheelClassifier, installCanvasClipboard, isCanvasCommand, typedCharacter } from './canvasEditing';
import { isNoteEditorKey } from './noteEditor';
import { isControlActivation, isEditableTarget, keyboardEventToWasmKeyCode } from './keyMapping';
import { withCStrings } from './wasmStrings';
import type { QwertyPiano } from './qwertyPiano';

export interface InputBridgeCallbacks {
  onPlay?: () => void;
  onStop?: () => void;
  /** Computer-keyboard piano; gets first look at unmodified keys. */
  piano?: QwertyPiano;
  /** After every key the canvas got. */
  onCanvasKey?: () => void;
}

let inputBridgeInstalled = false;
let lastKeyDownCode = -1;
let lastKeyUpCode = -1;
/** Last pointer position over the canvas (CSS px): where a paste lands. */
let lastCanvasPointer: { x: number; y: number } | null = null;

/** Touch hold without movement → spawn menu (right-click equivalent). */
export const LONG_PRESS_MS = 500;
const LONG_PRESS_SLOP_PX = 10;

function getModifiers(e: KeyboardEvent | MouseEvent): number {
  let modifiers = 0;
  if (e.shiftKey) modifiers |= 1;
  if (e.altKey) modifiers |= 2;
  if (e.ctrlKey) modifiers |= 4;
  if (e.metaKey) modifiers |= 8;
  return modifiers;
}

export function getLastKeyCodes(): { down: number; up: number } {
  return { down: lastKeyDownCode, up: lastKeyUpCode };
}

interface TouchPoint {
  x: number;
  y: number;
  startX: number;
  startY: number;
}

/**
 * Pointer Events (mouse, touch, pen) → WASM. The canvas runs one gesture at a
 * time keyed by pointerId; two touches become pinch-zoom + pan, and a still
 * touch held for LONG_PRESS_MS opens the spawn menu.
 */
function installPointerInput(canvas: HTMLCanvasElement, module: BespokeSynthModule): void {
  const touches = new Map<number, TouchPoint>();
  let gesturePointer = -1;
  let pinching = false;
  let pinchDistance = 0;
  let pinchMidX = 0;
  let pinchMidY = 0;
  /** What the two fingers landed on: the canvas, or one axis of the piano roll. */
  let pinchTarget: 'canvas' | 'time' | 'pitch' = 'canvas';
  let longPressTimer: number | null = null;

  const clearLongPress = () => {
    if (longPressTimer !== null) window.clearTimeout(longPressTimer);
    longPressTimer = null;
  };

  const pinchMetrics = () => {
    const [a, b] = [...touches.values()];
    return {
      distance: Math.hypot(b.x - a.x, b.y - a.y),
      level: Math.abs(b.x - a.x) >= Math.abs(b.y - a.y),
      midX: (a.x + b.x) / 2,
      midY: (a.y + b.y) / 2,
    };
  };

  const cancelGesture = () => {
    if (gesturePointer >= 0) module._bespoke_pointer_cancel(gesturePointer);
    gesturePointer = -1;
  };

  canvas.addEventListener('pointerdown', (e) => {
    try {
      canvas.setPointerCapture(e.pointerId);
    } catch {
      // Synthetic events have no capturable pointer.
    }

    if (e.pointerType === 'touch') {
      e.preventDefault();
      touches.set(e.pointerId, { x: e.offsetX, y: e.offsetY, startX: e.offsetX, startY: e.offsetY });
      if (touches.size === 2) {
        // Second finger: abandon the one-finger drag and zoom/pan instead.
        clearLongPress();
        cancelGesture();
        pinching = true;
        const metrics = pinchMetrics();
        pinchDistance = metrics.distance;
        pinchMidX = metrics.midX;
        pinchMidY = metrics.midY;
        const onRoll = module._bespoke_note_editor_contains(pinchMidX, pinchMidY) === 1;
        pinchTarget = !onRoll ? 'canvas' : metrics.level ? 'time' : 'pitch';
        return;
      }
      if (touches.size > 2 || pinching) return;
      const x = e.offsetX;
      const y = e.offsetY;
      const pointerId = e.pointerId;
      clearLongPress();
      longPressTimer = window.setTimeout(() => {
        longPressTimer = null;
        if (gesturePointer !== pointerId) return;
        cancelGesture();
        module._bespoke_long_press(x, y);
      }, LONG_PRESS_MS);
    }

    gesturePointer = e.pointerId;
    module._bespoke_pointer_down(e.pointerId, e.offsetX, e.offsetY, e.button, getModifiers(e));
  });

  canvas.addEventListener('pointermove', (e) => {
    if (e.pointerType === 'touch') {
      const point = touches.get(e.pointerId);
      if (!point) return;
      point.x = e.offsetX;
      point.y = e.offsetY;
      if (Math.hypot(point.x - point.startX, point.y - point.startY) > LONG_PRESS_SLOP_PX) clearLongPress();
      if (pinching) {
        if (touches.size < 2) return;
        const metrics = pinchMetrics();
        const factor = pinchDistance > 0 && metrics.distance > 0 ? metrics.distance / pinchDistance : 1;
        const dx = metrics.midX - pinchMidX;
        const dy = metrics.midY - pinchMidY;
        if (pinchTarget === 'canvas') {
          if (factor !== 1) module._bespoke_canvas_zoom(factor, metrics.midX, metrics.midY);
          module._bespoke_canvas_pan(dx, dy);
        } else {
          const [across, down] = pinchTarget === 'time' ? [factor, 1] : [1, factor];
          module._bespoke_note_editor_pinch(across, down, metrics.midX, metrics.midY, dx, dy);
        }
        pinchDistance = metrics.distance;
        pinchMidX = metrics.midX;
        pinchMidY = metrics.midY;
        return;
      }
    }
    module._bespoke_pointer_move(e.pointerId, e.offsetX, e.offsetY);
  });

  const endPointer = (e: PointerEvent, cancelled: boolean) => {
    if (e.pointerType === 'touch') {
      touches.delete(e.pointerId);
      clearLongPress();
      if (pinching) {
        // Stay in pinch mode until every finger lifts; no stray drag afterwards.
        if (touches.size === 0) pinching = false;
        return;
      }
    }
    if (gesturePointer !== e.pointerId) return;
    gesturePointer = -1;
    if (cancelled) module._bespoke_pointer_cancel(e.pointerId);
    else module._bespoke_pointer_up(e.pointerId, e.offsetX, e.offsetY, e.button);
  };

  canvas.addEventListener('pointerup', (e) => endPointer(e, false));
  canvas.addEventListener('pointercancel', (e) => endPointer(e, true));
  canvas.addEventListener('lostpointercapture', (e) => {
    if (gesturePointer === e.pointerId) endPointer(e, true);
  });
}

function installMouseInput(canvas: HTMLCanvasElement, module: BespokeSynthModule): void {
  canvas.addEventListener('mousedown', (e) => {
    module._bespoke_mouse_down(e.offsetX, e.offsetY, e.button);
  });
  canvas.addEventListener('mouseup', (e) => {
    module._bespoke_mouse_up(e.offsetX, e.offsetY, e.button);
  });
  canvas.addEventListener('mousemove', (e) => {
    module._bespoke_mouse_move(e.offsetX, e.offsetY);
  });
}

/** Pixels per wheel "line" (Firefox reports DOM_DELTA_LINE, ~3 per notch, vs ~100 px elsewhere). */
const WHEEL_LINE_PX = 40;

/** Wheel deltas in pixels whatever the event's deltaMode. */
export function wheelDeltaPixels(e: Pick<WheelEvent, 'deltaX' | 'deltaY' | 'deltaMode'>, pageHeight: number) {
  const scale = e.deltaMode === 1 ? WHEEL_LINE_PX : e.deltaMode === 2 ? pageHeight : 1;
  return { x: e.deltaX * scale, y: e.deltaY * scale };
}

/**
 * Listeners that live on the canvas element itself. Called again for a replacement canvas
 * (renderer recovery swaps #canvas, since a canvas keeps its first context type).
 */
export function installCanvasInput(canvas: HTMLCanvasElement, module: BespokeSynthModule): void {
  if (typeof window.PointerEvent === 'function') {
    installPointerInput(canvas, module);
  } else {
    installMouseInput(canvas, module);
  }

  canvas.addEventListener('contextmenu', (e) => e.preventDefault());
  canvas.addEventListener('pointermove', (e) => {
    lastCanvasPointer = { x: e.offsetX, y: e.offsetY };
  });

  const wheel = new WheelClassifier();
  canvas.addEventListener(
    'wheel',
    (e) => {
      e.preventDefault();
      const delta = wheelDeltaPixels(e, canvas.clientHeight || window.innerHeight);
      if (module._bespoke_note_editor_wheel(delta.x, delta.y, e.offsetX, e.offsetY, getModifiers(e)) === 1) return;
      // A trackpad's two-finger scroll pans; pinch and mouse wheels zoom. An open menu scrolls either way.
      if (wheel.classify(e, e.timeStamp) === 'pan' && module._bespoke_is_text_entry_active() !== 1) {
        module._bespoke_canvas_pan(-delta.x, -delta.y);
        return;
      }
      module._bespoke_mouse_wheel(delta.x, delta.y);
    },
    { passive: false },
  );
}

/**
 * Single install point for DOM input → WASM bridge calls.
 * Idempotent: subsequent calls are no-ops.
 */
export function installInputBridge(
  canvas: HTMLCanvasElement,
  module: BespokeSynthModule,
  callbacks: InputBridgeCallbacks = {},
): void {
  if (inputBridgeInstalled) return;
  inputBridgeInstalled = true;

  installCanvasInput(canvas, module);
  installCanvasClipboard(module, isEditableTarget, () => {
    // Off the canvas (e.g. a toolbar paste), C++ falls back to the view centre.
    return lastCanvasPointer ?? { x: -1, y: -1 };
  });

  const piano = callbacks.piano;

  document.addEventListener('keydown', (e) => {
    // Enter and Space on a focused button press the button, not a canvas command or piano key.
    if (isEditableTarget(e.target) || isControlActivation(e)) return;
    const modifiers = getModifiers(e);
    const keyCode = keyboardEventToWasmKeyCode(e);
    lastKeyDownCode = keyCode;

    // A canvas text field (spawn / find search, rename, comment) owns typing while it is open:
    // characters go in as text, so any layout, shifted symbols and accents arrive as typed.
    const typingInCanvas = module._bespoke_is_text_entry_active() === 1;
    const typed = typingInCanvas ? typedCharacter(e) : null;
    if (typed !== null) {
      e.preventDefault();
      withCStrings(module, [typed], (ptr) => {
        module._bespoke_text_input(ptr);
      });
      return;
    }
    if (piano && !typingInCanvas && piano.handleKeyDown(e)) {
      e.preventDefault();
      return;
    }

    // Undo/redo, select all, duplicate, find, spawn menu: canvas commands, not the browser's.
    const inNoteEditor = module._bespoke_note_editor_has_focus() === 1;
    if (isCanvasCommand(e) || (inNoteEditor && isNoteEditorKey(e))) e.preventDefault();
    module._bespoke_key_down(keyCode, modifiers);
    callbacks.onCanvasKey?.();
  });

  // The menu key opens the piano roll's own menu.
  document.addEventListener('contextmenu', (e) => {
    if (e.target === document.body && module._bespoke_note_editor_has_focus() === 1) e.preventDefault();
  });

  document.addEventListener('keyup', (e) => {
    const modifiers = getModifiers(e);
    const keyCode = keyboardEventToWasmKeyCode(e);
    lastKeyUpCode = keyCode;
    // Note-offs must land even if focus moved to a text field mid-note.
    if (piano?.handleKeyUp(e)) return;
    if (isEditableTarget(e.target)) return;
    module._bespoke_key_up(keyCode, modifiers);
  });

  window.addEventListener('blur', () => piano?.releaseAll());

  const playBtn = document.getElementById('playBtn');
  const stopBtn = document.getElementById('stopBtn');

  playBtn?.addEventListener('click', () => {
    callbacks.onPlay?.();
  });

  stopBtn?.addEventListener('click', () => {
    callbacks.onStop?.();
  });
}

/** Test-only: reset idempotency guard between page loads in unit tests. */
export function resetInputBridgeForTests(): void {
  inputBridgeInstalled = false;
  lastKeyDownCode = -1;
  lastKeyUpCode = -1;
  lastCanvasPointer = null;
}
