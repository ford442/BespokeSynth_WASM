/**
 * The page's one AudioContext.
 *
 * Browsers warn about, and may hold the output device for, an AudioContext created before the user
 * has interacted with the page, so none is created at load: the first one is made by the first
 * gesture that needs audio (Play, the microphone) and every backend, the microphone capture and the
 * status monitor share it afterwards. The first backend that is tried and fails leaves it open for
 * the next one, instead of each opening and closing a context of its own.
 *
 * The device rate is read from that context (`bespoke_set_external_sample_rate`, called by each
 * backend as it starts); samples decoded before it existed are resampled then
 * (`SampleStore::convertResidentTo`). Until then the engine assumes `ASSUMED_SAMPLE_RATE`.
 */

/** What samples are decoded at until a context shows the device's rate (the commonest output rate). */
export const ASSUMED_SAMPLE_RATE = 48000;

export type AudioContextFactory = () => AudioContext;

export function createAudioContext(): AudioContext {
  return new AudioContext({ latencyHint: 'interactive' });
}

export class SharedAudioContext {
  private context: AudioContext | null = null;
  private readonly create: AudioContextFactory;
  private readonly listeners = new Set<(context: AudioContext) => void>();
  private created = 0;

  constructor(create: AudioContextFactory = createAudioContext) {
    this.create = create;
  }

  /** Whether the browser has Web Audio at all (a check; nothing is created). */
  static supported(): boolean {
    return typeof AudioContext !== 'undefined';
  }

  /** The context if one exists. Never creates one, so it is safe to call before a gesture. */
  peek(): AudioContext | null {
    return this.context && this.context.state !== 'closed' ? this.context : null;
  }

  /** How many contexts this page created: one, unless the browser closed it. */
  get createdCount(): number {
    return this.created;
  }

  /**
   * The shared context, created on the first call. Call it from a user gesture (a click on Play,
   * the microphone toggle). A context the browser closed is replaced.
   */
  acquire(): AudioContext {
    const existing = this.peek();
    if (existing) return existing;
    const context = this.create();
    this.context = context;
    this.created += 1;
    for (const listener of this.listeners) listener(context);
    return context;
  }

  /** Called with each context this creates (the first, normally). */
  onCreated(listener: (context: AudioContext) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  /** Page shutdown: releases the output device. */
  async close(): Promise<void> {
    const context = this.context;
    this.context = null;
    if (context && context.state !== 'closed') await context.close().catch(() => undefined);
  }
}

export const sharedAudioContext = new SharedAudioContext();
