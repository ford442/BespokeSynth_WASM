/**
 * Reads a Standard MIDI File (types 0 and 1) into note clips: one per track, or one per channel
 * where a track holds several. The file is untrusted: every length is checked against what is
 * there, the counts are capped, and a file that makes no sense is refused with a reason. Nothing
 * here throws.
 */

import { DEFAULT_MEMBER_BEND_RANGE, MAX_BEND_RANGE } from '../mpe/mpeSettings';
import type { NoteExpression } from '../mpe/noteExpression';

/** Longest file read. A big orchestral score is a few hundred kilobytes. */
export const MAX_MIDI_BYTES = 8 * 1024 * 1024;
/** Clips made of one file: each is a module on the canvas. */
export const MAX_IMPORTED_CLIPS = 32;
/** Notes over all clips of one file. */
export const MAX_IMPORTED_NOTES = 65536;
/** kMaxClipNotes, kMaxClipBeats and kMinClipNoteBeats (wasm/include/BespokeWasm/NoteClip.h). */
export const MAX_CLIP_NOTES = 16384;
export const MAX_CLIP_BEATS = 16384;
const MIN_NOTE_BEATS = 1 / 960;

export interface ImportedNote {
  /** Beats (quarter notes) from the start of the file. */
  start: number;
  length: number;
  pitch: number;
  /** Above 0, up to 1. */
  velocity: number;
  /** An MPE note's own: bend and slide as it was struck, pressure at its peak. */
  expression?: NoteExpression;
}

export interface ImportedClip {
  name: string;
  /** Beats; the same for every clip of a file, so they loop together. */
  length: number;
  /** By start, then pitch. */
  notes: ImportedNote[];
}

export interface MidiFileContents {
  clips: ImportedClip[];
  /** The tempo at the first note; null when the file names none. */
  bpm: number | null;
  /** The tempo changes after the first note. Clips are in beats, so only `bpm` can be used. */
  changesTempo: boolean;
  /** The first time signature; 4/4 when the file names none. */
  timeSignature: { beats: number; unit: number };
  /** Notes left out because of a limit. */
  droppedNotes: number;
  /** Tracks or channels with notes that were left out because of MAX_IMPORTED_CLIPS. */
  droppedClips: number;
  /** A track ended early or held bytes that are no MIDI; what came before them was read. */
  damaged: boolean;
}

export type MidiReadResult = { ok: true; file: MidiFileContents } | { ok: false; error: string };

interface RawNote {
  startTick: number;
  endTick: number;
  channel: number;
  pitch: number;
  velocity: number;
  expression: NoteExpression;
}

interface RawTrack {
  name: string;
  notes: RawNote[];
  /** Channels that sent a bend, a pressure or CC74, as bits. */
  expressive: number;
}

interface TempoEvent {
  tick: number;
  microsPerQuarter: number;
}

interface FileState {
  tempos: TempoEvent[];
  signature: { tick: number; beats: number; unit: number } | null;
  noteCount: number;
  droppedNotes: number;
  damaged: boolean;
  /** Channels an MPE Configuration Message made members of a zone, as bits. */
  mpeMembers: number;
}

const SLIDE_CENTRE = 64 / 127;

/** Bounds-checked reading: past the end every read gives -1 and `failed` stays set. */
class ByteReader {
  at: number;
  failed = false;
  private readonly bytes: Uint8Array;
  private readonly end: number;

  constructor(bytes: Uint8Array, start: number, end: number) {
    this.bytes = bytes;
    this.at = start;
    this.end = Math.min(end, bytes.length);
  }

  get done(): boolean {
    return this.at >= this.end;
  }

  u8(): number {
    if (this.at >= this.end) {
      this.failed = true;
      return -1;
    }
    return this.bytes[this.at++];
  }

  /** A variable-length quantity: at most four bytes. */
  varLen(): number {
    let value = 0;
    for (let i = 0; i < 4; i += 1) {
      const byte = this.u8();
      if (byte < 0) return -1;
      value = value * 128 + (byte & 0x7f);
      if (byte < 0x80) return value;
    }
    this.failed = true;
    return -1;
  }

  /** `length` bytes, or null when they are not all there. */
  take(length: number): Uint8Array | null {
    if (length < 0 || length > this.end - this.at) {
      this.failed = true;
      return null;
    }
    this.at += length;
    return this.bytes.subarray(this.at - length, this.at);
  }
}

function u16(bytes: Uint8Array, at: number): number {
  return (bytes[at] << 8) | bytes[at + 1];
}

function u32(bytes: Uint8Array, at: number): number {
  return ((bytes[at] << 24) | (bytes[at + 1] << 16) | (bytes[at + 2] << 8) | bytes[at + 3]) >>> 0;
}

function tagAt(bytes: Uint8Array, at: number): string {
  return String.fromCharCode(...bytes.subarray(at, at + 4));
}

/** A name as text on one line: UTF-8 where it is, else Latin-1 as older files have it. */
function readText(bytes: Uint8Array): string {
  const part = bytes.subarray(0, 256);
  let text: string;
  try {
    text = new TextDecoder('utf-8', { fatal: part.length === bytes.length }).decode(part);
  } catch {
    text = new TextDecoder('latin1').decode(part);
  }
  // eslint-disable-next-line no-control-regex -- control characters are what it removes
  return text.replace(/[\u0000-\u001f\u007f-\u009f\ufffd]+/g, ' ').trim();
}

/** Notes waiting for their note-off, first in first out. */
class OpenNotes {
  private readonly queues = new Map<number, { notes: Array<RawNote | null>; next: number }>();

  /** `note` null: one that was left out, whose note-off must not end another note. */
  push(key: number, note: RawNote | null): void {
    const queue = this.queues.get(key);
    if (queue) queue.notes.push(note);
    else this.queues.set(key, { notes: [note], next: 0 });
  }

  end(key: number, tick: number): void {
    const queue = this.queues.get(key);
    if (!queue) return;
    const note = queue.notes[queue.next++];
    if (note) note.endTick = tick;
    if (queue.next >= queue.notes.length) this.queues.delete(key);
  }

  endAll(tick: number): void {
    for (const { notes, next } of this.queues.values()) {
      for (let i = next; i < notes.length; i += 1) {
        const note = notes[i];
        if (note) note.endTick = tick;
      }
    }
    this.queues.clear();
  }
}

interface ChannelState {
  bend: number;
  slide: number;
  rpn: number;
  /** The note pressure goes to: an MPE channel has one at a time. */
  latest: RawNote | null;
}

function readMeta(type: number, data: Uint8Array, tick: number, track: RawTrack, file: FileState): void {
  if (type === 0x03 && !track.name) {
    track.name = readText(data);
  } else if (type === 0x51 && data.length >= 3) {
    const microsPerQuarter = (data[0] << 16) | (data[1] << 8) | data[2];
    if (microsPerQuarter > 0) file.tempos.push({ tick, microsPerQuarter });
  } else if (type === 0x58 && data.length >= 2) {
    const beats = data[0];
    const earlier = !file.signature || tick < file.signature.tick;
    if (earlier && beats >= 1 && beats <= 64 && data[1] <= 6) file.signature = { tick, beats, unit: 2 ** data[1] };
  }
}

function readTrack(bytes: Uint8Array, start: number, end: number, file: FileState): RawTrack {
  const reader = new ByteReader(bytes, start, end);
  const track: RawTrack = { name: '', notes: [], expressive: 0 };
  const open = new OpenNotes();
  const channels = Array.from({ length: 16 }, (): ChannelState => ({ bend: 0, slide: SLIDE_CENTRE, rpn: -1, latest: null }));
  let bendRange = DEFAULT_MEMBER_BEND_RANGE;
  let tick = 0;
  let running = 0;

  while (!reader.done) {
    const delta = reader.varLen();
    if (reader.failed) break;
    tick += delta;
    let status = reader.u8();
    if (status === 0xff) {
      const type = reader.u8();
      const data = reader.take(reader.varLen());
      if (!data) break;
      if (type === 0x2f) break;
      readMeta(type, data, tick, track, file);
      continue;
    }
    if (status === 0xf0 || status === 0xf7) {
      if (!reader.take(reader.varLen())) break;
      continue;
    }
    // Running status: strictly a meta event ends it, but files exist that count on it lasting.
    let data1: number;
    if (status >= 0x80) {
      data1 = reader.u8();
    } else {
      data1 = status;
      status = running;
    }
    // System messages have no place in a file, and a data byte needs a status before it.
    if (status < 0x80 || status >= 0xf0 || data1 < 0 || data1 > 0x7f) {
      reader.failed = true;
      break;
    }
    running = status;
    const command = status & 0xf0;
    const channel = status & 0x0f;
    let data2 = 0;
    if (command !== 0xc0 && command !== 0xd0) {
      data2 = reader.u8();
      if (data2 < 0 || data2 > 0x7f) {
        reader.failed = true;
        break;
      }
    }

    const state = channels[channel];
    const key = (channel << 7) | data1;
    if (command === 0x90 && data2 > 0) {
      if (file.noteCount >= MAX_IMPORTED_NOTES) {
        file.droppedNotes += 1;
        open.push(key, null);
        state.latest = null;
        continue;
      }
      file.noteCount += 1;
      const note: RawNote = {
        startTick: tick,
        endTick: tick,
        channel,
        pitch: data1,
        velocity: data2 / 127,
        expression: { bend: state.bend * bendRange, pressure: 0, slide: state.slide },
      };
      track.notes.push(note);
      open.push(key, note);
      state.latest = note;
    } else if (command === 0x80 || command === 0x90) {
      open.end(key, tick);
      if (state.latest?.pitch === data1) state.latest = null;
    } else if (command === 0xe0) {
      const offset = ((data2 << 7) | data1) - 8192;
      state.bend = offset > 0 ? offset / 8191 : offset / 8192;
      track.expressive |= 1 << channel;
    } else if (command === 0xd0) {
      if (state.latest) state.latest.expression.pressure = Math.max(state.latest.expression.pressure, data1 / 127);
      track.expressive |= 1 << channel;
    } else if (command === 0xb0) {
      if (data1 === 74) {
        state.slide = data2 / 127;
        track.expressive |= 1 << channel;
      } else if (data1 === 101) {
        state.rpn = data2 << 7;
      } else if (data1 === 100) {
        state.rpn = state.rpn < 0 ? -1 : (state.rpn & 0x3f80) | data2;
      } else if (data1 === 6 && state.rpn === 0 && channel > 0) {
        bendRange = Math.min(data2, MAX_BEND_RANGE);
      } else if (data1 === 6 && state.rpn === 6 && (channel === 0 || channel === 15)) {
        const members = Math.min(data2, 15);
        for (let i = 1; i <= members; i += 1) file.mpeMembers |= 1 << (channel === 0 ? i : 15 - i);
      }
    }
  }
  if (reader.failed) file.damaged = true;
  open.endAll(tick);
  return track;
}

/** Whether no channel of `notes` (by start) has two notes at once: MPE gives each note a channel. */
function oneNotePerChannel(notes: readonly RawNote[]): boolean {
  const ends = new Array<number>(16).fill(-1);
  for (const note of notes) {
    if (note.startTick < ends[note.channel]) return false;
    ends[note.channel] = note.endTick;
  }
  return true;
}

function channelsOf(notes: readonly RawNote[]): number {
  return notes.reduce((bits, note) => bits | (1 << note.channel), 0);
}

/**
 * A track played on an MPE instrument: its notes sit on member channels, which here are voices and
 * not instruments. Either the file says so, or several channels have one note at a time each, move
 * them, and leave the master channel out.
 */
function isMpeTrack(track: RawTrack, declaredMembers: number): boolean {
  const used = channelsOf(track.notes);
  if (declaredMembers !== 0) return (used & declaredMembers) === used;
  const several = (used & (used - 1)) !== 0;
  return several && (used & 1) === 0 && (used & track.expressive) !== 0 && oneNotePerChannel(track.notes);
}

interface NoteGroup {
  name: string;
  notes: RawNote[];
  expressive: boolean;
}

function groupNotes(tracks: readonly RawTrack[], file: FileState, fileName: string): NoteGroup[] {
  const groups: NoteGroup[] = [];
  const single = tracks.filter((track) => track.notes.length > 0).length === 1;
  tracks.forEach((track, index) => {
    if (track.notes.length === 0) return;
    track.notes.sort((a, b) => a.startTick - b.startTick || a.pitch - b.pitch);
    const mpe = isMpeTrack(track, file.mpeMembers);
    const name = track.name || (single ? fileName : `Track ${index + 1}`);
    const channels = [...new Set(track.notes.map((note) => note.channel))].sort((a, b) => a - b);
    if (mpe || channels.length === 1) {
      groups.push({ name, notes: track.notes, expressive: mpe });
      return;
    }
    for (const channel of channels) {
      groups.push({
        name: `${name} ch ${channel + 1}`,
        notes: track.notes.filter((note) => note.channel === channel),
        expressive: false,
      });
    }
  });
  return groups;
}

/** The tempo at `tick`, or the first one when none was set yet. `tempos` is in time order. */
function tempoAt(tempos: readonly TempoEvent[], tick: number): TempoEvent | null {
  let found: TempoEvent | null = tempos.length > 0 ? tempos[0] : null;
  for (const tempo of tempos) if (tempo.tick <= tick) found = tempo;
  return found;
}

/** Ticks per beat; a file timed in frames per second gets its beats from the tempo. */
function ticksPerBeat(division: number, bpm: number): number {
  if ((division & 0x8000) === 0) return division;
  const frames = 256 - (division >> 8);
  const framesPerSecond = frames === 29 ? 30000 / 1001 : frames;
  return (framesPerSecond * (division & 0xff) * 60) / bpm;
}

/**
 * Reads `bytes`. `fileName` names a clip whose track has no name. Notes that start past the longest
 * clip or go over a limit are left out and counted.
 */
export function readMidiFile(bytes: Uint8Array, fileName = 'MIDI'): MidiReadResult {
  if (bytes.length > MAX_MIDI_BYTES) return { ok: false, error: 'the file is too large' };
  if (bytes.length < 14 || tagAt(bytes, 0) !== 'MThd') return { ok: false, error: 'it is not a MIDI file' };
  const headerLength = u32(bytes, 4);
  const format = u16(bytes, 8);
  const division = u16(bytes, 12);
  if (headerLength < 6 || headerLength > bytes.length - 8) return { ok: false, error: 'its header is damaged' };
  if (format > 1) return { ok: false, error: `type ${format} MIDI files are not supported` };

  const file: FileState = { tempos: [], signature: null, noteCount: 0, droppedNotes: 0, damaged: false, mpeMembers: 0 };
  const tracks: RawTrack[] = [];
  let trackCount = 0;
  // Fewer than 8 bytes at the end are padding; a missing track shows in the count below.
  for (let at = 8 + headerLength; bytes.length - at >= 8; ) {
    const length = u32(bytes, at + 4);
    const start = at + 8;
    if (length > bytes.length - start) file.damaged = true;
    // Chunks of other types are skipped, as the format asks. A track without notes keeps its place
    // for the "Track N" names, up to a point no real file reaches.
    if (tagAt(bytes, at) === 'MTrk') {
      trackCount += 1;
      const track = readTrack(bytes, start, start + length, file);
      if (track.notes.length > 0 || tracks.length < 1024) tracks.push(track);
    }
    at = start + length;
  }
  if (trackCount < u16(bytes, 10)) file.damaged = true;
  if (file.noteCount === 0) return { ok: false, error: file.damaged ? 'it is damaged' : 'it has no notes' };

  const first = tracks.reduce((tick, track) => track.notes.reduce((t, note) => Math.min(t, note.startTick), tick), Infinity);
  file.tempos.sort((a, b) => a.tick - b.tick);
  const tempo = tempoAt(file.tempos, first);
  const bpm = tempo ? 60_000_000 / tempo.microsPerQuarter : null;
  const perBeat = ticksPerBeat(division, bpm ?? 120);
  if (!(perBeat > 0)) return { ok: false, error: 'its header is damaged' };

  const groups = groupNotes(tracks, file, fileName);
  const kept = groups.slice(0, MAX_IMPORTED_CLIPS);
  let droppedNotes = file.droppedNotes;
  for (const group of groups.slice(MAX_IMPORTED_CLIPS)) droppedNotes += group.notes.length;

  let end = 0;
  const clips = kept.map((group): ImportedClip => {
    const notes: ImportedNote[] = [];
    for (const raw of group.notes) {
      const start = raw.startTick / perBeat;
      if (notes.length >= MAX_CLIP_NOTES || start >= MAX_CLIP_BEATS) {
        droppedNotes += 1;
        continue;
      }
      const length = Math.min(Math.max(MIN_NOTE_BEATS, (raw.endTick - raw.startTick) / perBeat), MAX_CLIP_BEATS - start);
      const note: ImportedNote = { start, length, pitch: raw.pitch, velocity: raw.velocity };
      if (group.expressive) note.expression = raw.expression;
      notes.push(note);
      end = Math.max(end, start + length);
    }
    return { name: group.name, length: 0, notes };
  }).filter((clip) => clip.notes.length > 0);
  if (clips.length === 0) return { ok: false, error: `its notes start after ${MAX_CLIP_BEATS.toLocaleString('en-US')} beats` };

  const timeSignature = file.signature ? { beats: file.signature.beats, unit: file.signature.unit } : { beats: 4, unit: 4 };
  const bar = (timeSignature.beats * 4) / timeSignature.unit;
  const length = Math.min(MAX_CLIP_BEATS, Math.max(1, Math.ceil(end / bar - 1e-6)) * bar);
  for (const clip of clips) clip.length = length;
  return {
    ok: true,
    file: {
      clips,
      bpm,
      changesTempo: tempo !== null && file.tempos.some((t) => t.tick > first && t.microsPerQuarter !== tempo.microsPerQuarter),
      timeSignature,
      droppedNotes,
      droppedClips: groups.length - kept.length,
      damaged: file.damaged,
    },
  };
}

/** The clips as the patch JSON `bespoke_import_note_clips` reads: one `noteclip` module each. */
export function clipsToPatchJson(clips: readonly ImportedClip[]): string {
  return JSON.stringify({
    modules: clips.map((clip, index) => ({
      id: index + 1,
      type: 'noteclip',
      title: clip.name,
      extras: {
        clip: JSON.stringify({
          length: clip.length,
          notes: clip.notes.map(({ start, length, pitch, velocity, expression }) =>
            expression
              ? [start, length, pitch, velocity, expression.bend, expression.pressure, expression.slide]
              : [start, length, pitch, velocity],
          ),
        }),
      },
    })),
  });
}
