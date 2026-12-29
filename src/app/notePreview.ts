import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import type { SharedAudioContext } from '../audio/sharedAudioContext';

/** How long a note sounds that nothing holds down (an arrow key moved it). */
export const PREVIEW_MS = 220;
const TONE_LEVEL = 0.16;
const TONE_FADE_S = 0.03;

type Timer = ReturnType<typeof setTimeout>;

/**
 * Notes clicked in the piano roll, one at a time. While the transport plays they go out on the
 * clip's own cables, so they are heard on its synth. The engine renders nothing while stopped, so
 * then (and for a clip that is not patched) a plain tone gives the pitch instead.
 */
export class NotePreview {
  private readonly getModule: () => BespokeSynthModule | null;
  private readonly contexts: Pick<SharedAudioContext, 'acquire'>;
  /** What ends the note that sounds. */
  private end: (() => void) | null = null;
  private timer: Timer | null = null;

  constructor(getModule: () => BespokeSynthModule | null, contexts: Pick<SharedAudioContext, 'acquire'>) {
    this.getModule = getModule;
    this.contexts = contexts;
  }

  /** `pitch` below 0 only ends the note before. */
  hear(moduleId: number, pitch: number, velocity: number, held: boolean): void {
    this.stop();
    const module = this.getModule();
    if (!module || pitch < 0) return;
    if (module._bespoke_preview_note(moduleId, pitch, velocity, 1) === 1) {
      this.end = () => {
        this.getModule()?._bespoke_preview_note(moduleId, pitch, 0, 0);
      };
    } else {
      this.end = this.startTone(module._bespoke_get_note_frequency(pitch), velocity);
    }
    if (!held) this.timer = setTimeout(() => this.stop(), PREVIEW_MS);
  }

  stop(): void {
    if (this.timer !== null) clearTimeout(this.timer);
    this.timer = null;
    const end = this.end;
    this.end = null;
    end?.();
  }

  private startTone(frequency: number, velocity: number): (() => void) | null {
    if (!(frequency > 0)) return null;
    let context: AudioContext;
    try {
      context = this.contexts.acquire();
    } catch {
      return null; // no audio here: the editor works without it
    }
    if (context.state === 'suspended') void context.resume().catch(() => undefined);
    const level = context.createGain();
    const tone = context.createOscillator();
    tone.type = 'triangle';
    tone.frequency.value = frequency;
    level.gain.setValueAtTime(0, context.currentTime);
    level.gain.linearRampToValueAtTime(TONE_LEVEL * (0.3 + 0.7 * velocity), context.currentTime + 0.005);
    tone.connect(level).connect(context.destination);
    tone.onended = () => level.disconnect();
    tone.start();
    return () => {
      level.gain.setTargetAtTime(0, context.currentTime, TONE_FADE_S / 3);
      tone.stop(context.currentTime + 2 * TONE_FADE_S);
    };
  }
}
