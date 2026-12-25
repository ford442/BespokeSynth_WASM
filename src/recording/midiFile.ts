/**
 * MIDI capture for takes: what was played while a take recorded, written as a Standard MIDI File
 * (format 1: a tempo track, then one track per source). Times are kept in seconds from the start of
 * the take and turned into ticks at the take's starting tempo, so every note lands where it was
 * heard even if the tempo moved during the take.
 */

/** Ticks per quarter note. */
export const MIDI_PPQ = 480;

const CHANNEL_PRESSURE = 0xd0;
const PITCH_BEND = 0xe0;

export type MidiCaptureSource = 'performance' | 'graph';

export interface CapturedEvent {
  /** Seconds since the take started (never negative). */
  time: number;
  /**
   * A channel voice message: 0x80/0x90 note off/on, 0xB0 control change, 0xE0 pitch bend, 0xD0
   * channel pressure (two bytes; the third is 0 and is not written).
   */
  bytes: [number, number, number];
}

export interface MidiTrack {
  name: string;
  events: CapturedEvent[];
}

function pushVarLen(out: number[], value: number): void {
  let v = Math.max(0, Math.floor(value));
  const bytes = [v & 0x7f];
  v >>>= 7;
  while (v > 0) {
    bytes.unshift((v & 0x7f) | 0x80);
    v >>>= 7;
  }
  out.push(...bytes);
}

function pushU32(out: number[], value: number): void {
  out.push((value >>> 24) & 0xff, (value >>> 16) & 0xff, (value >>> 8) & 0xff, value & 0xff);
}

function chunk(type: string, body: number[]): number[] {
  const out: number[] = [];
  for (let i = 0; i < 4; i += 1) out.push(type.charCodeAt(i));
  pushU32(out, body.length);
  out.push(...body);
  return out;
}

function metaText(type: number, text: string): number[] {
  const bytes = Array.from(new TextEncoder().encode(text.slice(0, 120)));
  const out = [0x00, 0xff, type];
  pushVarLen(out, bytes.length);
  out.push(...bytes);
  return out;
}

export function secondsToTicks(seconds: number, bpm: number, ppq = MIDI_PPQ): number {
  return Math.max(0, Math.round((seconds * bpm * ppq) / 60));
}

/**
 * Encodes a format-1 file: track 0 holds the tempo (and the take's name), then one track per
 * non-empty input track. Events are sorted by time; at the same tick a note-off goes before a
 * note-on, so a repeated key is not cut by its own release.
 */
export function encodeMidiFile(tracks: MidiTrack[], options: { bpm: number; name?: string; ppq?: number }): Uint8Array {
  const ppq = options.ppq ?? MIDI_PPQ;
  const bpm = options.bpm > 0 && Number.isFinite(options.bpm) ? options.bpm : 120;
  const used = tracks.filter((track) => track.events.length > 0);

  const tempoTrack: number[] = [];
  if (options.name) tempoTrack.push(...metaText(0x03, options.name));
  const microsPerQuarter = Math.round(60_000_000 / bpm);
  tempoTrack.push(0x00, 0xff, 0x51, 0x03, (microsPerQuarter >> 16) & 0xff, (microsPerQuarter >> 8) & 0xff, microsPerQuarter & 0xff);
  tempoTrack.push(0x00, 0xff, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08); // 4/4
  tempoTrack.push(0x00, 0xff, 0x2f, 0x00);

  const body: number[] = [];
  body.push(...chunk('MThd', [0x00, 0x01, 0x00, used.length + 1, (ppq >> 8) & 0xff, ppq & 0xff]));
  body.push(...chunk('MTrk', tempoTrack));
  for (const track of used) {
    const events = track.events
      .map((event, index) => ({ ...event, index, tick: secondsToTicks(event.time, bpm, ppq) }))
      .sort((a, b) => {
        if (a.tick !== b.tick) return a.tick - b.tick;
        const aOff = isNoteOff(a.bytes) ? 0 : 1;
        const bOff = isNoteOff(b.bytes) ? 0 : 1;
        return aOff - bOff || a.index - b.index;
      });
    const data: number[] = [...metaText(0x03, track.name)];
    let last = 0;
    for (const event of events) {
      pushVarLen(data, event.tick - last);
      last = event.tick;
      data.push(event.bytes[0] & 0xff, event.bytes[1] & 0x7f);
      if ((event.bytes[0] & 0xf0) !== CHANNEL_PRESSURE) data.push(event.bytes[2] & 0x7f);
    }
    data.push(0x00, 0xff, 0x2f, 0x00);
    body.push(...chunk('MTrk', data));
  }
  return Uint8Array.from(body);
}

function isNoteOff(bytes: [number, number, number]): boolean {
  const command = bytes[0] & 0xf0;
  return command === 0x80 || (command === 0x90 && bytes[2] === 0);
}

const TRACK_NAMES: Record<MidiCaptureSource, string> = {
  performance: 'Performance',
  graph: 'Graph',
};

/**
 * Collects note, CC, pitch-bend and channel-pressure events while a take records, so an MPE
 * performance keeps its expression. `performance` is what was played on the instrument (QWERTY
 * piano, MIDI in, script notes with no cable); `graph` is what the patch itself
 * played (sequencers, arpeggiator, chorder output...), as the engine reports it for the MIDI output.
 * Notes still held at the end get their note-off there, so the file never leaves a key down.
 */
export class MidiCapture {
  private startMs = 0;
  private active = false;
  private readonly tracks = new Map<MidiCaptureSource, CapturedEvent[]>();
  private readonly held = new Map<MidiCaptureSource, Set<number>>();
  private readonly now: () => number;

  constructor(now: () => number = () => performance.now()) {
    this.now = now;
  }

  get isCapturing(): boolean {
    return this.active;
  }

  start(atMs = this.now()): void {
    this.startMs = atMs;
    this.active = true;
    this.tracks.clear();
    this.held.clear();
  }

  /** A channel message at `atMs` (the performance.now() clock); ignored unless capturing. */
  add(source: MidiCaptureSource, bytes: ArrayLike<number>, atMs = this.now()): void {
    if (!this.active || bytes.length < 2) return;
    const status = bytes[0] & 0xff;
    const command = status & 0xf0;
    if (command === CHANNEL_PRESSURE) {
      this.push(source, [status, bytes[1] & 0x7f, 0], atMs);
      return;
    }
    if (bytes.length < 3) return;
    if (command !== 0x80 && command !== 0x90 && command !== 0xb0 && command !== PITCH_BEND) return;
    const message: CapturedEvent['bytes'] = [status, bytes[1] & 0x7f, bytes[2] & 0x7f];
    const key = ((status & 0x0f) << 7) | message[1];
    let held = this.held.get(source);
    if (!held) this.held.set(source, (held = new Set()));
    if (command === 0x90 && message[2] > 0) held.add(key);
    else if (command === 0x80 || command === 0x90) {
      // A release for a key pressed before the take started has nothing to end.
      if (!held.delete(key)) return;
    }
    this.push(source, message, atMs);
  }

  private push(source: MidiCaptureSource, bytes: CapturedEvent['bytes'], atMs: number): void {
    let events = this.tracks.get(source);
    if (!events) this.tracks.set(source, (events = []));
    events.push({ time: Math.max(0, (atMs - this.startMs) / 1000), bytes });
  }

  noteOn(source: MidiCaptureSource, channel: number, pitch: number, velocity127: number, atMs?: number): void {
    this.add(source, [0x90 | (channel & 0x0f), pitch, Math.max(1, Math.min(127, Math.round(velocity127)))], atMs);
  }

  noteOff(source: MidiCaptureSource, channel: number, pitch: number, atMs?: number): void {
    this.add(source, [0x80 | (channel & 0x0f), pitch, 0], atMs);
  }

  /** Note-ons captured so far, over all sources. */
  noteCount(): number {
    let count = 0;
    for (const events of this.tracks.values()) {
      for (const event of events) if ((event.bytes[0] & 0xf0) === 0x90 && event.bytes[2] > 0) count += 1;
    }
    return count;
  }

  /** Ends the capture at `atMs`: releases held notes there and returns the tracks (empty ones dropped). */
  stop(atMs = this.now()): MidiTrack[] {
    if (!this.active) return [];
    const end = Math.max(0, (atMs - this.startMs) / 1000);
    for (const [source, held] of this.held) {
      const events = this.tracks.get(source);
      if (!events) continue;
      for (const key of held) events.push({ time: end, bytes: [0x80 | (key >> 7), key & 0x7f, 0] });
    }
    this.active = false;
    const result: MidiTrack[] = [];
    for (const source of ['performance', 'graph'] as const) {
      const events = this.tracks.get(source);
      if (events && events.length > 0) result.push({ name: TRACK_NAMES[source], events });
    }
    return result;
  }
}
