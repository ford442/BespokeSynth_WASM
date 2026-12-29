/**
 * Browser-side pieces of the canvas editor that the WASM canvas cannot do itself: typed text
 * (layout-aware, so `KeyboardEvent.key` rather than key codes), which shortcuts to take from the
 * browser, telling a trackpad's two-axis scroll (pan) from a mouse wheel (zoom), and the system
 * clipboard (copy / cut / paste carry patch JSON, or the text of notes while the piano roll has the
 * keyboard, so they work across tabs).
 */
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readCString, withCStrings } from './wasmStrings';

/** Modifier bits of the key events the canvas gets. */
interface ModifierKeys {
  ctrlKey: boolean;
  metaKey: boolean;
  altKey?: boolean;
  shiftKey?: boolean;
}

/** A key press that types one character (Alt can, e.g. Option+E on a Mac; Ctrl / Cmd cannot). */
export function typedCharacter(e: ModifierKeys & { key: string }): string | null {
  if (e.ctrlKey || e.metaKey) return null;
  return [...e.key].length === 1 ? e.key : null;
}

/** Ctrl / Cmd shortcuts the canvas handles, so the browser's own (select page, find, bookmark) must not run. */
const CANVAS_COMMAND_CODES = new Set(['KeyA', 'KeyD', 'KeyF', 'KeyK', 'KeyY', 'KeyZ']);

export function isCanvasCommand(e: ModifierKeys & { code: string; key: string }): boolean {
  if (e.key === '/') return true;
  return (e.ctrlKey || e.metaKey) && CANVAS_COMMAND_CODES.has(e.code);
}

/** How long a horizontal component keeps the rest of a scroll gesture panning. */
export const WHEEL_PAN_LATCH_MS = 250;

/**
 * Wheel → zoom or pan. Pinch on a trackpad (and Ctrl + wheel) arrive with ctrlKey and zoom. A
 * trackpad's two-finger scroll is pixel-mode and has a horizontal component somewhere in the
 * gesture; once seen, the gesture keeps panning until it pauses. A plain mouse wheel zooms, as before.
 */
export class WheelClassifier {
  private panUntil = 0;

  classify(e: { deltaX: number; deltaY: number; deltaMode: number; ctrlKey: boolean }, nowMs: number): 'zoom' | 'pan' {
    if (e.ctrlKey || e.deltaMode !== 0) {
      this.panUntil = 0;
      return 'zoom';
    }
    // Small fractional deltas are a trackpad's momentum; mouse notches are whole tens of pixels.
    const trackpadLike = e.deltaX !== 0 || (!Number.isInteger(e.deltaY) && Math.abs(e.deltaY) < 10);
    if (trackpadLike || nowMs < this.panUntil) {
      this.panUntil = nowMs + WHEEL_PAN_LATCH_MS;
      return 'pan';
    }
    return 'zoom';
  }
}

/** Clipboard text that looks like a patch (the canvas validates it properly). */
export function looksLikePatchJson(text: string): boolean {
  const trimmed = text.trimStart();
  return trimmed.startsWith('{') && trimmed.includes('"modules"');
}

/** Notes copied in the piano roll: the text form of a note clip. */
export function looksLikeNotes(text: string): boolean {
  const trimmed = text.trimStart();
  return trimmed.startsWith('{') && trimmed.includes('"notes"') && !trimmed.includes('"modules"');
}

/**
 * copy / cut / paste on the document carry the selection as patch JSON. Text fields elsewhere on
 * the page keep the browser's behaviour.
 */
export function installCanvasClipboard(
  module: BespokeSynthModule,
  isEditable: (target: EventTarget | null) => boolean,
  pastePoint: () => { x: number; y: number },
): void {
  const copySelection = (e: ClipboardEvent): boolean => {
    if (isEditable(e.target) || !e.clipboardData) return false;
    if (module._bespoke_is_text_entry_active() === 1) return false;
    const json = readCString(module, module._bespoke_copy_selection_json());
    if (!json) return false;
    e.clipboardData.setData('text/plain', json);
    e.preventDefault();
    return true;
  };

  document.addEventListener('copy', (e) => {
    copySelection(e);
  });
  document.addEventListener('cut', (e) => {
    if (copySelection(e)) module._bespoke_delete_selection();
  });
  document.addEventListener('paste', (e) => {
    if (isEditable(e.target) || !e.clipboardData) return;
    const text = e.clipboardData.getData('text/plain');
    if (module._bespoke_is_text_entry_active() === 1) {
      // Into the canvas text field (titles and search drop line breaks; comments keep them).
      e.preventDefault();
      withCStrings(module, [text], (ptr) => {
        module._bespoke_text_input(ptr);
      });
      return;
    }
    if (!looksLikePatchJson(text) && !(looksLikeNotes(text) && module._bespoke_note_editor_has_focus() === 1)) return;
    e.preventDefault();
    const { x, y } = pastePoint();
    withCStrings(module, [text], (ptr) => module._bespoke_paste_json(ptr, x, y));
  });
}
