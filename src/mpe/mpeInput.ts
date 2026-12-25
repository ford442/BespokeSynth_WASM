import { nextNoteId, type ExpressiveNoteSink, type NoteExpression } from './noteExpression';
import {
  DEFAULT_MASTER_BEND_RANGE,
  DEFAULT_MEMBER_BEND_RANGE,
  DEFAULT_MPE_SETTINGS,
  MAX_BEND_RANGE,
  manualZones,
  type MpeSettings,
  type MpeZones,
} from './mpeSettings';

const LOWER_MASTER = 0;
const UPPER_MASTER = 15;

const CC_DATA_ENTRY_MSB = 6;
const CC_DATA_ENTRY_LSB = 38;
const CC_SLIDE = 74;
const CC_NRPN_LSB = 98;
const CC_NRPN_MSB = 99;
const CC_RPN_LSB = 100;
const CC_RPN_MSB = 101;
const CC_ALL_SOUND_OFF = 120;
const CC_ALL_NOTES_OFF = 123;

const RPN_BEND_RANGE = 0;
const RPN_MPE_CONFIGURATION = 6;
const RPN_NONE = 0x3fff;

/** Bend 0x2000 is centre; both ends reach the full range though there is one step less above it. */
function bendFraction(lsb: number, msb: number): number {
  const offset = ((msb << 7) | lsb) - 8192;
  return offset > 0 ? offset / 8191 : offset / 8192;
}

interface ChannelState {
  /** The parameter that data entry sets on this channel. */
  rpn: number;
  /** -1..1 of the bend range, so a range that changes later applies to a bend already held. */
  bend: number;
  pressure: number;
  slide: number;
  /** Notes held on this channel by pitch: their note ids. */
  notes: Map<number, number>;
}

/** The controller's own slide until it sends one: the centre, as the MPE specification has it. */
const SLIDE_CENTRE = 64 / 127;

function freshChannel(): ChannelState {
  return { rpn: RPN_NONE, bend: 0, pressure: 0, slide: SLIDE_CENTRE, notes: new Map() };
}

type Zone = 'lower' | 'upper';

/**
 * Reads one MIDI input as MPE: in a zone every note has a member channel to itself, so that
 * channel's pitch bend, channel pressure and CC74 are the note's own. Each becomes a gesture with a
 * note id. Messages outside the zones are left alone (handle returns false) and play as they always
 * did, and so do control changes a zone does not define.
 *
 * Zones come from the controller's MPE Configuration Message (RPN 6 on channel 1 or 16) or, set by
 * hand, from the settings. The master channel's bend and pressure apply to every note of its zone.
 */
export class MpeInput {
  private readonly sink: ExpressiveNoteSink;
  private readonly channels = Array.from({ length: 16 }, freshChannel);
  private settings: Readonly<MpeSettings> = DEFAULT_MPE_SETTINGS;
  /** What the controller announced, kept while a manual mode overrides it. */
  private announced: MpeZones = { lower: 0, upper: 0 };
  private readonly memberRange: Record<Zone, number> = {
    lower: DEFAULT_MEMBER_BEND_RANGE,
    upper: DEFAULT_MEMBER_BEND_RANGE,
  };
  private readonly masterRange: Record<Zone, number> = {
    lower: DEFAULT_MASTER_BEND_RANGE,
    upper: DEFAULT_MASTER_BEND_RANGE,
  };

  constructor(sink: ExpressiveNoteSink, settings?: Readonly<MpeSettings>) {
    this.sink = sink;
    if (settings) this.settings = settings;
  }

  /** The zones in force: the manual ones, or what the controller announced. */
  zones(): MpeZones {
    return manualZones(this.settings.input) ?? { ...this.announced };
  }

  /** Semitones a member channel's full bend means in `zone`. */
  bendRange(zone: Zone = 'lower'): number {
    return this.settings.bendRange > 0 ? this.settings.bendRange : this.memberRange[zone];
  }

  configure(settings: Readonly<MpeSettings>): void {
    // A held finger's channel may mean something else from here on; its note-off would miss it.
    if (settings.input !== this.settings.input) this.releaseAll();
    this.settings = settings;
  }

  /**
   * One MIDI message. true when it was MPE and is dealt with; false leaves it to the ordinary
   * channel handling (routeMidiMessage).
   */
  handle(data: ArrayLike<number>, eventTime?: number): boolean {
    const status = data.length > 0 ? data[0] : 0;
    if (status < 0x80 || status >= 0xf0) return false;
    const channel = status & 0x0f;
    const data1 = data.length > 1 ? data[1] & 0x7f : 0;
    const data2 = data.length > 2 ? data[2] & 0x7f : 0;
    const command = status & 0xf0;
    if (command === 0xb0) return this.controlChange(channel, data1, data2, eventTime);

    const zone = this.zoneOf(channel);
    if (!zone) return false;
    const state = this.channels[channel];
    switch (command) {
      case 0x90:
        if (data2 > 0) {
          this.noteOn(zone, channel, data1, data2 / 127, eventTime);
          return true;
        }
        return this.noteOff(channel, data1, eventTime);
      case 0x80:
        return this.noteOff(channel, data1, eventTime);
      case 0xd0:
        state.pressure = data1 / 127;
        break;
      case 0xe0:
        state.bend = bendFraction(data1, data2);
        break;
      default:
        return false;
    }
    this.sendExpression(zone, channel, eventTime);
    return true;
  }

  /** Note-off for every finger (the input went away, its zones changed). */
  releaseAll(eventTime?: number): void {
    for (let channel = 0; channel < 16; channel += 1) this.releaseChannel(channel, eventTime);
  }

  private zoneOf(channel: number): Zone | null {
    const zones = this.zones();
    if (zones.lower > 0 && channel <= zones.lower) return 'lower';
    if (zones.upper > 0 && channel >= UPPER_MASTER - zones.upper) return 'upper';
    return null;
  }

  private static masterOf(zone: Zone): number {
    return zone === 'lower' ? LOWER_MASTER : UPPER_MASTER;
  }

  private channelsOf(zone: Zone): number[] {
    return this.channels.map((_, channel) => channel).filter((channel) => this.zoneOf(channel) === zone);
  }

  private expressionOf(zone: Zone, channel: number): NoteExpression {
    const own = this.channels[channel];
    const masterChannel = MpeInput.masterOf(zone);
    const master = this.channels[masterChannel];
    const masterBend = master.bend * this.masterRange[zone];
    if (channel === masterChannel) return { bend: masterBend, pressure: own.pressure, slide: own.slide };
    return {
      bend: own.bend * this.bendRange(zone) + masterBend,
      pressure: Math.max(own.pressure, master.pressure),
      slide: own.slide,
    };
  }

  /** The new values of a channel's notes; the master channel's reach the whole zone. */
  private sendExpression(zone: Zone, channel: number, eventTime?: number): void {
    const affected = channel === MpeInput.masterOf(zone) ? this.channelsOf(zone) : [channel];
    for (const target of affected) {
      const { notes } = this.channels[target];
      if (notes.size === 0) continue;
      const expression = this.expressionOf(zone, target);
      for (const noteId of notes.values()) this.sink.expression(noteId, expression, eventTime);
    }
  }

  private noteOn(zone: Zone, channel: number, pitch: number, velocity: number, eventTime?: number): void {
    const { notes } = this.channels[channel];
    const previous = notes.get(pitch);
    const label = MpeInput.masterOf(zone);
    // The same key again with no release between: the first gesture is over.
    if (previous !== undefined) this.sink.noteOff(previous, label, pitch, eventTime);
    const noteId = nextNoteId();
    notes.set(pitch, noteId);
    this.sink.noteOn(noteId, label, pitch, velocity, this.expressionOf(zone, channel), eventTime);
  }

  /** false for a key pressed before the zone was set up: it started as an ordinary note. */
  private noteOff(channel: number, pitch: number, eventTime?: number): boolean {
    const { notes } = this.channels[channel];
    const noteId = notes.get(pitch);
    if (noteId === undefined) return false;
    notes.delete(pitch);
    const zone = this.zoneOf(channel) ?? 'lower';
    this.sink.noteOff(noteId, MpeInput.masterOf(zone), pitch, eventTime);
    return true;
  }

  private releaseChannel(channel: number, eventTime?: number): void {
    for (const pitch of [...this.channels[channel].notes.keys()]) this.noteOff(channel, pitch, eventTime);
  }

  private controlChange(channel: number, controller: number, value: number, eventTime?: number): boolean {
    const state = this.channels[channel];
    switch (controller) {
      case CC_RPN_MSB:
        state.rpn = (value << 7) | (state.rpn & 0x7f);
        break;
      case CC_RPN_LSB:
        state.rpn = (state.rpn & 0x3f80) | value;
        break;
      case CC_NRPN_MSB:
      case CC_NRPN_LSB:
        state.rpn = RPN_NONE;
        break;
      case CC_DATA_ENTRY_MSB:
        if (state.rpn === RPN_MPE_CONFIGURATION && (channel === LOWER_MASTER || channel === UPPER_MASTER)) {
          this.announceZone(channel === LOWER_MASTER ? 'lower' : 'upper', Math.min(value, 15), eventTime);
          return true;
        }
        break;
      default:
        break;
    }

    const zone = this.zoneOf(channel);
    if (!zone) return false;
    const isMaster = channel === MpeInput.masterOf(zone);
    switch (controller) {
      case CC_RPN_MSB:
      case CC_RPN_LSB:
      case CC_DATA_ENTRY_LSB: // cents of a bend range: no controller has any
        return true;
      case CC_DATA_ENTRY_MSB:
        if (state.rpn !== RPN_BEND_RANGE) return !isMaster;
        // One range for the whole zone, whichever member channel it came on.
        (isMaster ? this.masterRange : this.memberRange)[zone] = Math.min(value, MAX_BEND_RANGE);
        for (const target of isMaster ? [channel] : this.channelsOf(zone)) this.sendExpression(zone, target, eventTime);
        return true;
      case CC_SLIDE:
        // On the master channel CC74 is a plain controller: its mapping (filter cutoff) keeps working.
        if (isMaster) return false;
        state.slide = value / 127;
        this.sendExpression(zone, channel, eventTime);
        return true;
      case CC_ALL_SOUND_OFF:
      case CC_ALL_NOTES_OFF:
        for (const target of isMaster ? this.channelsOf(zone) : [channel]) this.releaseChannel(target, eventTime);
        return true;
      default:
        // Any other controller on a member channel belongs to one finger, never to CC learn.
        return !isMaster;
    }
  }

  /** MPE Configuration Message: the newest zone wins, and the other one shrinks to what is left. */
  private announceZone(zone: Zone, members: number, eventTime?: number): void {
    if (this.settings.input === 'auto') this.releaseAll(eventTime);
    const other: Zone = zone === 'lower' ? 'upper' : 'lower';
    this.announced[zone] = members;
    if (members > 0) this.announced[other] = Math.min(this.announced[other], Math.max(0, 14 - members));
    this.memberRange[zone] = DEFAULT_MEMBER_BEND_RANGE;
    this.masterRange[zone] = DEFAULT_MASTER_BEND_RANGE;
    for (const channel of this.channelsOf(zone)) {
      const { rpn, notes } = this.channels[channel];
      this.channels[channel] = { ...freshChannel(), rpn, notes };
    }
  }
}
