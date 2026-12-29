/**
 * The page's side of the piano roll, which draws itself on the canvas: its state as JSON, and a live
 * region that tells a screen reader what each key did there.
 */
import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { readJson } from './wasmStrings';

/** x, y, width, height in canvas CSS pixels. */
export type EditorRect = [x: number, y: number, width: number, height: number];

/** An open editor's state (PianoRoll::stateJson). */
export interface NoteEditorState {
  open: true;
  moduleId: number;
  focused: boolean;
  /** It covers the whole canvas (a small screen). */
  full: boolean;
  tool: 'draw' | 'select';
  snap: string;
  notes: number;
  selected: number;
  firstBeat: number;
  pxPerBeat: number;
  /** Row 0 is the pitch below this one. */
  topPitch: number;
  rowHeight: number;
  cursorBeat: number;
  cursorPitch: number;
  /** Clip beats; below 0 while the clip does not run. */
  playhead: number;
  panel: EditorRect;
  grid: EditorRect;
  keys: EditorRect;
  ruler: EditorRect;
  velocity: EditorRect;
  /** Width 0: left out for lack of room. */
  buttons: Record<'draw' | 'select' | 'snap' | 'scale' | 'edit' | 'view' | 'close', EditorRect>;
  menu: string[];
  /** For a screen reader; `announcements` counts them. */
  announcement: string;
  announcements: number;
}

export interface ClosedNoteEditor {
  open: false;
  announcement?: string;
  announcements?: number;
}

export function readNoteEditor(module: BespokeSynthModule): NoteEditorState | ClosedNoteEditor {
  return readJson<NoteEditorState | ClosedNoteEditor>(module, module._bespoke_get_note_editor_json(), { open: false });
}

/** Keys the editor uses that would otherwise scroll the page, go back in history or open a menu. */
const EDITOR_KEYS = new Set([
  'ArrowLeft', 'ArrowRight', 'ArrowUp', 'ArrowDown', 'Home', 'End', 'PageUp', 'PageDown', 'ContextMenu', 'Backspace',
]);

export function isNoteEditorKey(e: { key: string; shiftKey: boolean }): boolean {
  return EDITOR_KEYS.has(e.key) || (e.key === 'F10' && e.shiftKey);
}

/** Adds the live region. Returns what to call after every key the canvas got. */
export function setupNoteEditorAnnouncer(
  parent: HTMLElement,
  getModule: () => BespokeSynthModule | null,
): () => void {
  const region = document.createElement('div');
  region.id = 'noteEditorStatus';
  region.className = 'sr-only';
  region.setAttribute('role', 'status');
  parent.append(region);
  let heard = 0;
  let wasOpen = false;
  return () => {
    const module = getModule();
    if (!module) return;
    const state = readNoteEditor(module);
    if (!state.open) {
      if (wasOpen) region.textContent = 'Note editor closed';
      wasOpen = false;
      return;
    }
    wasOpen = true;
    if (state.announcements === heard) return;
    heard = state.announcements;
    region.textContent = state.announcement;
  };
}
