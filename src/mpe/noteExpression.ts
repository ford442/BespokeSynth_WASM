/**
 * Per-note expression on the host side (wasm/include/BespokeWasm/NoteExpression.h).
 *
 * A note id names one gesture: a finger on an MPE controller, a pointer on the on-screen keyboard.
 * Every note-on takes a new one, and expression is addressed to the id, never to a pitch or a
 * channel, so two fingers on one key stay apart.
 */

export interface NoteExpression {
  /** Semitones from the note's own pitch. */
  bend: number;
  /** 0..1 */
  pressure: number;
  /** 0..1 along the key (MPE timbre, CC74). */
  slide: number;
}

export const NO_EXPRESSION: Readonly<NoteExpression> = Object.freeze({ bend: 0, pressure: 0, slide: 0 });

/** kMaxNoteId. */
export const MAX_NOTE_ID = 0x7fffff;
/** Ids from here on belong to the notes a clip plays (kFirstClipNoteId, NoteClipModuleAdapter.h). */
export const FIRST_CLIP_NOTE_ID = 0x400000;

let lastNoteId = 0;

/** The id of a new gesture. One sequence for every input: ids meet in the same engine. */
export function nextNoteId(): number {
  lastNoteId = lastNoteId >= FIRST_CLIP_NOTE_ID - 1 ? 1 : lastNoteId + 1;
  return lastNoteId;
}

/** Where gestures go: straight to the engine (MIDI in), or also echoed (the on-screen keyboard). */
export interface ExpressiveNoteSink {
  /** `eventTime`: the input event's timeStamp (performance.now() ms). */
  noteOn(
    noteId: number,
    channel: number,
    pitch: number,
    velocity: number,
    expression: NoteExpression,
    eventTime?: number,
  ): void;
  noteOff(noteId: number, channel: number, pitch: number, eventTime?: number): void;
  expression(noteId: number, expression: NoteExpression, eventTime?: number): void;
}
