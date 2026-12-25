import type { MidiOutNote } from '../mpe/mpeOutput';
import { NO_EXPRESSION, type NoteExpression } from '../mpe/noteExpression';

/** Where echoed performance notes go; MidiOutputRouter satisfies it. */
export interface NoteEchoSink {
  sendNote(note: MidiOutNote): void;
}

/**
 * Echoes performance notes (QWERTY, the on-screen keyboard, or a script note with no cable) to the
 * MIDI output as played.
 *
 * When a Note processor with no cable is listening to the performance (chorder, arp...), the engine
 * reports that processor's output instead, so the raw key is held back to avoid sending it twice.
 * A note-on that did go out raw is always paired with its note-off, even if a processor appears
 * while the key is held, so the receiving device is never left with a stuck note.
 */
export class PerformanceEcho {
  private readonly sink: NoteEchoSink;
  private readonly isProcessed: () => boolean;
  /** Notes that went out raw: gestures by id (negative), others by channel and pitch. */
  private readonly echoedRaw = new Set<number>();

  constructor(sink: NoteEchoSink, isProcessed: () => boolean) {
    this.sink = sink;
    this.isProcessed = isProcessed;
  }

  echo(
    on: boolean,
    channel: number,
    pitch: number,
    velocity: number,
    noteId = 0,
    expression: NoteExpression = NO_EXPRESSION,
  ): void {
    const note = { pitch: pitch & 0x7f, channel: channel & 0x0f, noteId, expression };
    const key = noteId > 0 ? -noteId : note.channel * 128 + note.pitch;
    if (on) {
      if (this.isProcessed()) return;
      this.echoedRaw.add(key);
      this.sink.sendNote({ ...note, kind: 'on', velocity: Math.round(velocity * 127) });
    } else if (this.echoedRaw.delete(key)) {
      this.sink.sendNote({ ...note, kind: 'off', velocity: 0 });
    }
  }

  /** New expression for a gesture whose note went out raw. */
  expression(noteId: number, expression: NoteExpression): void {
    if (!this.echoedRaw.has(-noteId)) return;
    this.sink.sendNote({ kind: 'expression', pitch: 0, velocity: 0, channel: 0, noteId, expression });
  }
}
