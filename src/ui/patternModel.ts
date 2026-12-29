/**
 * What the outline's pattern grid shows and edits (no DOM): on / off cells in rows, in time from
 * left to right. A step sequencer's masks and a note clip's notes are the same thing to it.
 */

import type { OutlineStepRow } from '../app/outline';

export interface PatternCell {
  on: boolean;
  /** A note that began in an earlier column still sounds. */
  held: boolean;
  /** False past the end of a row that is shorter than the others. */
  enabled: boolean;
  /** All of it in words: place, state and, for a note, its length and velocity. */
  label: string;
}

export interface PatternPlace {
  row: number;
  column: number;
}

export interface Pattern {
  readonly rows: number;
  readonly columns: number;
  /** "Kick", "C4". */
  rowLabel(row: number): string;
  /** "Steps 17 to 32", "Bar 2": the name of a page of PAGE_COLUMNS. */
  pageLabel(page: number): string;
  cell(row: number, column: number): PatternCell;
  /** Turns a cell on or off. Each edit returns what to tell the user, or null when nothing changed. */
  toggle(row: number, column: number): string | null;
  /** Longer or shorter by columns, louder or softer by steps; patterns without either leave it out. */
  adjust?(row: number, column: number, longer: number, louder: number): string | null;
  /** Moves what is in a cell; the place it went to. */
  move?(row: number, column: number, rows: number, columns: number): PatternPlace | null;
  /** The next (1) or previous (-1) cell that is on, in time and then from the top row down. */
  next(row: number, column: number, direction: 1 | -1): PatternPlace | null;
}

export const PAGE_COLUMNS = 16;

export function pageCount(pattern: Pick<Pattern, 'columns'>): number {
  return Math.max(1, Math.ceil(pattern.columns / PAGE_COLUMNS));
}

// ---- step sequencers -----------------------------------------------------------------------------

/** The rows of a module's Mask16 controls; an edit writes the one control that holds the cell. */
export class StepPattern implements Pattern {
  readonly rows: number;
  readonly columns: number;
  private readonly data: readonly OutlineStepRow[];
  private readonly write: (control: string, value: number) => void;

  constructor(data: readonly OutlineStepRow[], write: (control: string, value: number) => void) {
    this.data = data;
    this.write = write;
    this.rows = data.length;
    this.columns = Math.max(1, ...data.map((row) => row.steps));
  }

  rowLabel(row: number): string {
    return this.data[row].label;
  }

  pageLabel(page: number): string {
    const first = page * PAGE_COLUMNS + 1;
    return `Steps ${first} to ${Math.min(first + PAGE_COLUMNS - 1, this.columns)}`;
  }

  /** A row has the controls for the cells it uses, and no others. */
  private isOn(row: number, column: number): boolean {
    const { steps, words } = this.data[row];
    return column < steps && ((words[Math.floor(column / 16)].value >> (column % 16)) & 1) === 1;
  }

  cell(row: number, column: number): PatternCell {
    const { label, cell, steps } = this.data[row];
    const enabled = column < steps;
    const on = this.isOn(row, column);
    return { on, held: false, enabled, label: `${label}, ${cell} ${column + 1}, ${!enabled ? 'not used' : on ? 'on' : 'off'}` };
  }

  toggle(row: number, column: number): string | null {
    const { label, cell, steps, words } = this.data[row];
    if (column >= steps) return null;
    const word = words[Math.floor(column / 16)];
    this.write(word.name, word.value ^ (1 << (column % 16)));
    return `${label}, ${cell} ${column + 1} ${this.isOn(row, column) ? 'off' : 'on'}`;
  }

  next(row: number, column: number, direction: 1 | -1): PatternPlace | null {
    const total = this.rows * this.columns;
    for (let at = column * this.rows + row + direction; at >= 0 && at < total; at += direction) {
      const place = { row: at % this.rows, column: Math.floor(at / this.rows) };
      if (this.isOn(place.row, place.column)) return place;
    }
    return null;
  }
}

// ---- note clips ----------------------------------------------------------------------------------

/** [start, length, pitch, velocity] in beats and 0..1, then expression if any (kept as it is). */
export type ClipTuple = [start: number, length: number, pitch: number, velocity: number, ...expression: number[]];

export interface ClipData {
  length: number;
  notes: ClipTuple[];
}

export function parseClip(text: string): ClipData | null {
  try {
    const clip = JSON.parse(text) as Partial<ClipData> | null;
    return clip && typeof clip.length === 'number' && Array.isArray(clip.notes) ? (clip as ClipData) : null;
  } catch {
    return null;
  }
}

/** A column is a sixteenth note, a page a bar. */
export const CLIP_COLUMN_BEATS = 0.25;
const PITCHES = 128;
const MAX_CLIP_NOTES = 16384;
const VELOCITY_STEP = 5 / 127;
const PITCH_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

export function pitchName(pitch: number): string {
  return `${PITCH_NAMES[pitch % 12]}${Math.floor(pitch / 12) - 1}`;
}

const number = (value: number): string => String(Math.round(value * 1000) / 1000);
const beats = (value: number): string => `${number(value)} beat${value === 1 ? '' : 's'}`;

/** The notes of a clip by the sixteenth they start in; row 0 is the highest pitch. An edit writes a whole clip. */
export class ClipPattern implements Pattern {
  readonly rows = PITCHES;
  readonly columns: number;
  private readonly clip: ClipData;
  private readonly write: (clip: string) => void;
  /** Indices into the clip by row, in the order of their starts. */
  private readonly byRow = new Map<number, number[]>();

  constructor(clip: ClipData, write: (clip: string) => void) {
    this.clip = clip;
    this.write = write;
    const last = clip.notes.at(-1)?.[0] ?? 0; // notes past the end of the clip are kept, so they are shown
    this.columns = Math.max(1, Math.ceil(clip.length / CLIP_COLUMN_BEATS - 1e-6), ClipPattern.columnOf(last) + 1);
    clip.notes.forEach((note, index) => {
      const row = PITCHES - 1 - note[2];
      const entries = this.byRow.get(row);
      if (entries) entries.push(index);
      else this.byRow.set(row, [index]);
    });
  }

  private static columnOf(start: number): number {
    return Math.floor(start / CLIP_COLUMN_BEATS + 1e-6);
  }

  rowLabel(row: number): string {
    return pitchName(PITCHES - 1 - row);
  }

  pageLabel(page: number): string {
    return `Bar ${page + 1}`;
  }

  /** The row to look at first: the one of the clip's first note, else middle C. */
  firstRow(): number {
    return PITCHES - 1 - (this.clip.notes[0]?.[2] ?? 60);
  }

  private at(row: number, column: number): number[] {
    return (this.byRow.get(row) ?? []).filter((index) => ClipPattern.columnOf(this.clip.notes[index][0]) === column);
  }

  cell(row: number, column: number): PatternCell {
    const start = column * CLIP_COLUMN_BEATS;
    const place = `${this.rowLabel(row)}, bar ${Math.floor(start / 4) + 1} beat ${number((start % 4) + 1)}`;
    const notes = this.at(row, column).map((index) => this.clip.notes[index]);
    if (notes.length > 0) {
      const words = notes.map((note) => `note, ${beats(note[1])}, velocity ${Math.round(note[3] * 127)}`);
      return { on: true, held: false, enabled: true, label: `${place}, ${words.join('; ')}` };
    }
    const held = (this.byRow.get(row) ?? []).some((index) => {
      const note = this.clip.notes[index];
      return note[0] < start && note[0] + note[1] > start + 1e-6;
    });
    return { on: false, held, enabled: true, label: `${place}, ${held ? 'still sounding' : 'empty'}` };
  }

  /** Writes the clip with `change` applied to copies of the notes in a cell; null keeps none of them. */
  private edit(indices: readonly number[], change: (note: ClipTuple) => ClipTuple | null): void {
    const chosen = new Set(indices);
    const notes = this.clip.notes.flatMap((note, index) => {
      if (!chosen.has(index)) return [note];
      const changed = change([...note]);
      return changed ? [changed] : [];
    });
    this.write(JSON.stringify({ length: this.clip.length, notes }));
  }

  toggle(row: number, column: number): string | null {
    const here = this.at(row, column);
    if (here.length > 0) {
      this.edit(here, () => null);
      return `${this.rowLabel(row)} deleted`;
    }
    if (this.clip.notes.length >= MAX_CLIP_NOTES) return `A clip holds ${MAX_CLIP_NOTES} notes: nothing was added`;
    const added: ClipTuple = [column * CLIP_COLUMN_BEATS, CLIP_COLUMN_BEATS, PITCHES - 1 - row, 0.8];
    this.write(JSON.stringify({ length: this.clip.length, notes: [...this.clip.notes, added] }));
    return `${this.rowLabel(row)} added`;
  }

  adjust(row: number, column: number, longer: number, louder: number): string | null {
    const here = this.at(row, column);
    if (here.length === 0) return null;
    let told = '';
    this.edit(here, (note) => {
      const least = Math.min(note[1], CLIP_COLUMN_BEATS);
      note[1] = Math.max(least, note[1] + longer * CLIP_COLUMN_BEATS);
      note[3] = Math.min(1, Math.max(1 / 127, note[3] + louder * VELOCITY_STEP));
      told = longer !== 0 ? beats(note[1]) : `velocity ${Math.round(note[3] * 127)}`;
      return note;
    });
    return told;
  }

  move(row: number, column: number, rows: number, columns: number): PatternPlace | null {
    const here = this.at(row, column);
    const to = { row: row + rows, column: column + columns };
    if (here.length === 0 || to.row < 0 || to.row >= PITCHES || to.column < 0) return null;
    this.edit(here, (note) => {
      note[0] += columns * CLIP_COLUMN_BEATS;
      note[2] -= rows;
      return note;
    });
    return to;
  }

  next(row: number, column: number, direction: 1 | -1): PatternPlace | null {
    let best: PatternPlace | null = null;
    const order = (place: PatternPlace): number => place.column * PITCHES + place.row;
    const from = order({ row, column });
    for (const note of this.clip.notes) {
      const place = { row: PITCHES - 1 - note[2], column: ClipPattern.columnOf(note[0]) };
      const at = order(place);
      if ((at - from) * direction > 0 && (!best || (at - order(best)) * direction < 0)) best = place;
    }
    return best;
  }
}
