import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import { NoteClock, type NoteClockContext } from '../audio/noteClock';
import { MidiClock, MidiOutputRouter, configureMpeInput } from '../midi';
import { loadMpeSettings, sanitizeMpeSettings, saveMpeSettings, type MpeSettings } from '../mpe/mpeSettings';
import type { ExpressiveNoteSink, NoteExpression } from '../mpe/noteExpression';
import { ClipRecordPump } from './clipRecording';
import { GraphNotePump } from './graphMidiOut';
import { PerformanceEcho } from './performanceEcho';
import { QwertyPiano, type QwertyPianoState } from './qwertyPiano';

export function isMidiClockRequested(search: string = window.location.search): boolean {
  const value = new URLSearchParams(search).get('midiClock');
  return value === '1' || value === 'true';
}

/**
 * Local performance surface: QWERTY piano, on-screen keyboard and script notes go to the WASM voice
 * path (same as hardware MIDI in) and are echoed to the selected MIDI output.
 * Notes the graph itself plays (sequencers, drums, arp...) reach the same output
 * through the GraphNotePump, so the two paths together cover everything audible.
 */
export class LiveInstrument {
  readonly midiOut = new MidiOutputRouter();
  readonly graphNotes: GraphNotePump;
  readonly clipRecords: ClipRecordPump;
  readonly piano: QwertyPiano;
  private clock: MidiClock | null = null;
  private audioClock: () => NoteClockContext | null = () => null;
  /** Start times for QWERTY and MIDI-in notes on the AudioWorklet engine's clock. */
  readonly noteClock = new NoteClock(() => this.audioClock());
  private readonly echo: PerformanceEcho;
  private readonly getModule: () => BespokeSynthModule | null;
  private mpe: MpeSettings = loadMpeSettings();
  private readonly listeners = new Set<(state: QwertyPianoState) => void>();
  /** A take's MIDI capture: every performance note as played (QWERTY, script notes with no cable). */
  private performanceListener: ((bytes: number[], atMs: number) => void) | null = null;

  constructor(getModule: () => BespokeSynthModule | null) {
    this.getModule = getModule;
    this.graphNotes = new GraphNotePump(getModule, this.midiOut);
    this.clipRecords = new ClipRecordPump(getModule);
    this.echo = new PerformanceEcho(
      this.midiOut,
      () => (getModule()?._bespoke_performance_notes_processed() ?? 0) === 1,
    );
    this.piano = new QwertyPiano(
      {
        noteOn: (channel, pitch, velocity, eventTime) => this.noteOn(channel, pitch, velocity, eventTime),
        noteOff: (channel, pitch, eventTime) => this.noteOff(channel, pitch, eventTime),
      },
      (state) => this.listeners.forEach((listener) => listener(state)),
    );
    this.applyMpeSettings();
  }

  getMpeSettings(): Readonly<MpeSettings> {
    return this.mpe;
  }

  /** Changes how MPE is read and sent, and remembers it on this computer. */
  setMpeSettings(change: Partial<MpeSettings>): void {
    this.mpe = sanitizeMpeSettings({ ...this.mpe, ...change });
    saveMpeSettings(this.mpe);
    this.applyMpeSettings();
  }

  private applyMpeSettings(): void {
    configureMpeInput(this.mpe);
    this.midiOut.setMpe(this.mpe.output);
  }

  onPianoChange(listener: (state: QwertyPianoState) => void): void {
    this.listeners.add(listener);
  }

  /** `eventTime`: when it was played (Event.timeStamp); the engine starts it that far apart from the others. */
  noteOn(channel: number, pitch: number, velocity: number, eventTime?: number): void {
    const ch = this.playChannel(channel);
    this.getModule()?._bespoke_midi_note_on(ch, pitch, velocity, this.noteTime(eventTime));
    this.echoPerformanceNote(true, ch, pitch, velocity, eventTime);
  }

  noteOff(channel: number, pitch: number, eventTime?: number): void {
    const ch = this.playChannel(channel);
    this.getModule()?._bespoke_midi_note_off(ch, pitch, this.noteTime(eventTime));
    this.echoPerformanceNote(false, ch, pitch, 0, eventTime);
  }

  /** Gestures of the on-screen keyboard: played, and echoed to the MIDI output like QWERTY notes. */
  readonly gestures: ExpressiveNoteSink = {
    noteOn: (noteId, channel, pitch, velocity, expression, eventTime) => {
      const ch = this.playChannel(channel);
      const { bend, pressure, slide } = expression;
      this.getModule()?._bespoke_expressive_note_on(
        noteId, ch, pitch, velocity, bend, pressure, slide, this.noteTime(eventTime),
      );
      this.echoPerformanceNote(true, ch, pitch, velocity, eventTime, noteId, expression);
    },
    noteOff: (noteId, channel, pitch, eventTime) => {
      const ch = this.playChannel(channel);
      this.getModule()?._bespoke_expressive_note_off(noteId, ch, pitch, this.noteTime(eventTime));
      this.echoPerformanceNote(false, ch, pitch, 0, eventTime, noteId);
    },
    expression: (noteId, expression, eventTime) => {
      const { bend, pressure, slide } = expression;
      this.getModule()?._bespoke_note_expression(noteId, bend, pressure, slide, this.noteTime(eventTime));
      this.echo.expression(noteId, expression);
    },
  };

  /** Hands every performance note to `listener` as played (a take's MIDI capture), until set to null. */
  setPerformanceListener(listener: ((bytes: number[], atMs: number) => void) | null): void {
    this.performanceListener = listener;
  }

  /** AudioContext seconds to start a note played at `eventTime`, or 0 (at once) without the AudioWorklet engine. */
  noteTime(eventTime?: number): number {
    return this.noteClock.stamp(eventTime);
  }

  /** The AudioWorklet engine's context while it plays (null otherwise: notes are not timed). */
  setAudioClock(getContext: () => NoteClockContext | null): void {
    this.audioClock = getContext;
  }

  /**
   * Sends a performance note (QWERTY, or a script note with no cable) to the MIDI output as played.
   * Held back when a Note processor owns the performance: the graph reports its output instead.
   */
  echoPerformanceNote(
    on: boolean,
    channel: number,
    pitch: number,
    velocity: number,
    eventTime?: number,
    noteId = 0,
    expression?: NoteExpression,
  ): void {
    this.echo.echo(on, channel, pitch, velocity, noteId, expression);
    if (this.performanceListener) {
      const status = (on ? 0x90 : 0x80) | (channel & 0x0f);
      const vel = on ? Math.max(1, Math.min(127, Math.round(velocity * 127))) : 0;
      this.performanceListener([status, pitch & 0x7f, vel], eventTime ?? performance.now());
    }
  }

  /** Delay graph notes by the audio still queued ahead of the speakers, so MIDI lands with the sound. */
  setGraphNoteLatency(latencyMs: () => number): void {
    this.graphNotes.setLatencySource(latencyMs);
  }

  /** Local notes follow the graph's note-channel filter so they are never filtered out. */
  private playChannel(channel: number): number {
    const listen = this.getModule()?._bespoke_get_midi_note_channel() ?? -1;
    return listen >= 0 ? listen : channel;
  }

  /** Starts MIDI clock/transport out when ?midiClock=1. */
  enableClockIfRequested(): boolean {
    if (!isMidiClockRequested() || this.clock) return this.clock !== null;
    this.clock = new MidiClock(this.midiOut, {
      isPlaying: () => (this.getModule()?._bespoke_is_transport_playing() ?? 0) === 1,
      bpm: () => this.getModule()?._bespoke_get_tempo() ?? 120,
    });
    this.clock.start();
    return true;
  }

  /**
   * Starts taking notes from the engine: to the selected MIDI output (cheap while no port is selected),
   * and into the note clips that record.
   */
  startGraphNotes(): void {
    this.graphNotes.start();
    this.clipRecords.start();
  }

  isClockRunning(): boolean {
    return this.clock !== null;
  }
}
