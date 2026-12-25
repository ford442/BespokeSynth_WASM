import { nextNoteId, type ExpressiveNoteSink, type NoteExpression } from './noteExpression';

/** Two octaves and the C above them. */
export const TOUCH_KEY_COUNT = 25;

const WHITE_OFFSETS = [0, 2, 4, 5, 7, 9, 11];
const BLACK_KEY_HEIGHT = 0.62;
const BLACK_KEY_WIDTH = 0.6; // of a white key
/** Sideways wobble, in white keys, that leaves the pitch alone: a finger is not a point. */
const BEND_DEAD_ZONE = 0.25;

/** A key's rectangle, in fractions of the keyboard's width and height. */
export interface TouchKey {
  offset: number;
  black: boolean;
  x: number;
  width: number;
  height: number;
}

export function touchKeys(count = TOUCH_KEY_COUNT): TouchKey[] {
  const isWhite = (offset: number) => WHITE_OFFSETS.includes(offset % 12);
  const offsets = Array.from({ length: count }, (_, i) => i);
  const whiteWidth = 1 / offsets.filter(isWhite).length;
  let whites = 0;
  return offsets.map((offset) => {
    if (isWhite(offset)) {
      const key = { offset, black: false, x: whites * whiteWidth, width: whiteWidth, height: 1 };
      whites += 1;
      return key;
    }
    const width = whiteWidth * BLACK_KEY_WIDTH;
    return { offset, black: true, x: whites * whiteWidth - width / 2, width, height: BLACK_KEY_HEIGHT };
  });
}

/** The key under a point given in fractions of the keyboard; black keys lie over white ones. */
export function touchKeyAt(keys: readonly TouchKey[], x: number, y: number): TouchKey | null {
  const hit = (key: TouchKey) => x >= key.x && x < key.x + key.width && y >= 0 && y < key.height;
  return keys.find((key) => key.black && hit(key)) ?? keys.find((key) => !key.black && hit(key)) ?? null;
}

/**
 * A pointer's pressure, 0..1. Hardware that cannot measure it should report 0.5 while touching
 * (Pointer Events), but WebKit reports 0 for a finger; a pen's 0 is a real, very light touch.
 */
export function pointerPressure(pointerType: string, pressure: number): number {
  if (pressure > 0) return Math.min(1, pressure);
  return pointerType === 'pen' ? 0 : 0.5;
}

export interface TouchPointer {
  id: number;
  type: string;
  /** Position in fractions of the keyboard; a captured pointer may leave 0..1. */
  x: number;
  y: number;
  pressure: number;
  /** Event.timeStamp */
  time?: number;
}

interface Gesture {
  noteId: number;
  channel: number;
  pitch: number;
  key: TouchKey;
  startX: number;
}

/**
 * Pointers on the on-screen keyboard as gestures: how hard a pointer presses is the note's pressure,
 * how far up the key it is the slide, and a sideways drag bends the pitch by the keys it crosses.
 */
export class TouchKeys {
  readonly keys = touchKeys();
  private readonly whiteWidth = this.keys[0].width;
  private readonly gestures = new Map<number, Gesture>();
  private readonly sink: ExpressiveNoteSink;
  private readonly player: () => { basePitch: number; velocity: number; channel: number };

  constructor(
    sink: ExpressiveNoteSink,
    player: () => { basePitch: number; velocity: number; channel: number },
  ) {
    this.sink = sink;
    this.player = player;
  }

  down(pointer: TouchPointer): boolean {
    const key = touchKeyAt(this.keys, pointer.x, pointer.y);
    if (!key) return false;
    this.up(pointer.id, pointer.time);
    const { basePitch, velocity, channel } = this.player();
    const pitch = basePitch + key.offset;
    if (pitch < 0 || pitch > 127) return false;
    const gesture = { noteId: nextNoteId(), channel, pitch, key, startX: pointer.x };
    this.gestures.set(pointer.id, gesture);
    this.sink.noteOn(gesture.noteId, channel, pitch, velocity, this.expressionOf(gesture, pointer), pointer.time);
    return true;
  }

  move(pointer: TouchPointer): void {
    const gesture = this.gestures.get(pointer.id);
    if (gesture) this.sink.expression(gesture.noteId, this.expressionOf(gesture, pointer), pointer.time);
  }

  up(pointerId: number, time?: number): void {
    const gesture = this.gestures.get(pointerId);
    if (!gesture) return;
    this.gestures.delete(pointerId);
    this.sink.noteOff(gesture.noteId, gesture.channel, gesture.pitch, time);
  }

  releaseAll(): void {
    for (const pointerId of [...this.gestures.keys()]) this.up(pointerId);
  }

  heldPitches(): number[] {
    return [...this.gestures.values()].map((gesture) => gesture.pitch);
  }

  private expressionOf(gesture: Gesture, pointer: TouchPointer): NoteExpression {
    const moved = (pointer.x - gesture.startX) / this.whiteWidth;
    const beyond = Math.sign(moved) * Math.max(0, Math.abs(moved) - BEND_DEAD_ZONE);
    return {
      bend: (beyond * 12) / 7, // seven white keys are an octave
      pressure: pointerPressure(pointer.type, pointer.pressure),
      slide: Math.max(0, Math.min(1, 1 - pointer.y / gesture.key.height)),
    };
  }
}
