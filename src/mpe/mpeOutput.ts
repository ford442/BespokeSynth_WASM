import type { NoteExpression } from './noteExpression';
import { DEFAULT_MEMBER_BEND_RANGE } from './mpeSettings';

/** A note, or new expression for one, on its way to the MIDI output. */
export interface MidiOutNote {
  kind: 'on' | 'off' | 'expression';
  pitch: number;
  /** 0-127 */
  velocity: number;
  channel: number;
  /** The gesture it belongs to, 0 for none. Several notes share one after a chorder. */
  noteId: number;
  expression: NoteExpression;
}

/** The note as an ordinary MIDI message; null for expression, which plain MIDI has no place for. */
export function plainNoteBytes(note: MidiOutNote): number[] | null {
  if (note.kind === 'expression') return null;
  if (note.kind === 'off') return [0x80 | note.channel, note.pitch, 0];
  return [0x90 | note.channel, note.pitch, Math.max(1, Math.min(127, note.velocity))];
}

const MASTER = 0;
const MEMBERS = 15;
/** What a member channel is at for a note without expression. */
const NEUTRAL = { bend: 8192, pressure: 0, slide: 64 };

interface MemberChannel {
  notes: number;
  /** Order in which channels fell silent: the longest-silent one is reused first, for its release tail. */
  freedAt: number;
  /** Last values sent; -1 before the first, so every channel is set up once. */
  bend: number;
  pressure: number;
  slide: number;
}

interface SoundingNote {
  key: string;
  noteId: number;
  pitch: number;
  channel: number;
}

function unit7(value: number): number {
  return Math.max(0, Math.min(127, Math.round(value * 127)));
}

function bend14(semitones: number): number {
  const fraction = Math.max(-1, Math.min(1, semitones / DEFAULT_MEMBER_BEND_RANGE));
  return 8192 + Math.round(fraction * (fraction > 0 ? 8191 : 8192));
}

/**
 * Turns notes into MPE for one port: a lower zone over all channels, one member channel per note, so
 * each note's bend, pressure and slide (CC74) move only that note. Notes keep nothing of the channel
 * they were played on; every channel is taken by the zone.
 */
export class MpeOutput {
  private readonly members: MemberChannel[] = Array.from({ length: MEMBERS }, () => ({
    notes: 0,
    freedAt: 0,
    bend: -1,
    pressure: -1,
    slide: -1,
  }));
  private readonly sounding: SoundingNote[] = [];
  private clock = 0;

  /** The configuration messages that make the receiver an MPE instrument. */
  static begin(): number[][] {
    return [
      ...MpeOutput.registered(MASTER, 6, MEMBERS),
      ...MpeOutput.registered(MASTER + 1, 0, DEFAULT_MEMBER_BEND_RANGE),
    ];
  }

  /** Back to ordinary channels. */
  static end(): number[][] {
    return MpeOutput.registered(MASTER, 6, 0);
  }

  /** Sets a registered parameter and leaves none selected. */
  private static registered(channel: number, parameter: number, value: number): number[][] {
    const cc = 0xb0 | channel;
    return [
      [cc, 101, 0],
      [cc, 100, parameter],
      [cc, 6, value],
      [cc, 101, 127],
      [cc, 100, 127],
    ];
  }

  /** The messages for one event, in the order to send them. */
  encode(note: MidiOutNote): number[][] {
    if (note.kind === 'on') return this.noteOn(note);
    if (note.kind === 'off') return this.noteOff(note);
    const messages: number[][] = [];
    for (const sounding of this.sounding) {
      if (note.noteId === 0 || sounding.noteId !== note.noteId) continue;
      messages.push(...this.moveTo(sounding.channel, note));
    }
    return messages;
  }

  /** Note-offs for everything still sounding (the port or the mode changes). */
  releaseAll(): number[][] {
    const messages = this.sounding.map((note) => [0x80 | note.channel, note.pitch, 0]);
    for (const note of this.sounding.splice(0)) this.free(note.channel);
    return messages;
  }

  private static keyOf(note: MidiOutNote): string {
    return note.noteId !== 0 ? `${note.noteId}:${note.pitch}` : `c${note.channel}:${note.pitch}`;
  }

  private noteOn(note: MidiOutNote): number[][] {
    const messages = this.noteOff(note); // the same note again: one note-off per note-on
    const channel = this.allocate();
    this.members[channel - 1].notes += 1;
    this.sounding.push({ key: MpeOutput.keyOf(note), noteId: note.noteId, pitch: note.pitch, channel });
    messages.push(...this.moveTo(channel, note));
    messages.push([0x90 | channel, note.pitch, Math.max(1, Math.min(127, note.velocity))]);
    return messages;
  }

  private noteOff(note: MidiOutNote): number[][] {
    const key = MpeOutput.keyOf(note);
    const index = this.sounding.findIndex((sounding) => sounding.key === key);
    if (index < 0) return [];
    const [released] = this.sounding.splice(index, 1);
    this.free(released.channel);
    return [[0x80 | released.channel, released.pitch, 0]];
  }

  private free(channel: number): void {
    const member = this.members[channel - 1];
    member.notes = Math.max(0, member.notes - 1);
    if (member.notes === 0) member.freedAt = ++this.clock;
  }

  /** The channel with the fewest notes on it; among free ones the longest silent. */
  private allocate(): number {
    let best = 0;
    for (let i = 1; i < MEMBERS; i += 1) {
      const a = this.members[i];
      const b = this.members[best];
      if (a.notes < b.notes || (a.notes === b.notes && a.freedAt < b.freedAt)) best = i;
    }
    return best + 1;
  }

  /** Bend, pressure and slide of a member channel, only those that changed. */
  private moveTo(channel: number, note: MidiOutNote): number[][] {
    const member = this.members[channel - 1];
    const plain = note.noteId === 0;
    const bend = plain ? NEUTRAL.bend : bend14(note.expression.bend);
    const pressure = plain ? NEUTRAL.pressure : unit7(note.expression.pressure);
    const slide = plain ? NEUTRAL.slide : unit7(note.expression.slide);
    const messages: number[][] = [];
    if (bend !== member.bend) messages.push([0xe0 | channel, bend & 0x7f, bend >> 7]);
    if (pressure !== member.pressure) messages.push([0xd0 | channel, pressure]);
    if (slide !== member.slide) messages.push([0xb0 | channel, 74, slide]);
    member.bend = bend;
    member.pressure = pressure;
    member.slide = slide;
    return messages;
  }
}
