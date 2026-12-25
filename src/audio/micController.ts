import { describeMicError, type InputCaptureHandle } from './inputCapture';

export type MicState = 'off' | 'starting' | 'on';

export interface MicControllerOptions {
  /** Opens the microphone and wires it to whichever instance plays the graph. */
  start: () => Promise<InputCaptureHandle>;
  notify: (message: string, durationMs?: number) => void;
}

/**
 * The header Mic button. Opening the microphone takes a permission prompt and a worklet load, long
 * enough to click twice; a second click while it opens must not start a second capture (which
 * would leak the first stream and its worklet node for the rest of the session).
 */
export class MicController {
  private handle: InputCaptureHandle | null = null;
  private starting = false;
  private disposed = false;
  private readonly options: MicControllerOptions;

  constructor(options: MicControllerOptions) {
    this.options = options;
  }

  private readonly listeners = new Set<(state: MicState) => void>();

  /** Calls `listener` now and whenever the microphone opens or closes. */
  onChange(listener: (state: MicState) => void): () => void {
    this.listeners.add(listener);
    listener(this.state);
    return () => this.listeners.delete(listener);
  }

  private emit(): void {
    const state = this.state;
    for (const listener of this.listeners) listener(state);
  }

  get state(): MicState {
    if (this.starting) return 'starting';
    return this.handle?.running() ? 'on' : 'off';
  }

  async toggle(): Promise<void> {
    if (this.starting) {
      this.options.notify('Mic is still starting...');
      return;
    }
    if (this.handle?.running()) {
      this.stop();
      this.options.notify('Mic input off');
      return;
    }
    this.starting = true;
    this.emit();
    try {
      const handle = await this.options.start();
      if (this.disposed) {
        handle.stop();
        return;
      }
      this.handle = handle;
      this.options.notify('Mic input on');
    } catch (error) {
      console.error('Mic capture failed', error);
      this.options.notify(describeMicError(error), 6000);
    } finally {
      this.starting = false;
      this.emit();
    }
  }

  stop(): void {
    this.handle?.stop();
    this.handle = null;
    this.emit();
  }

  dispose(): void {
    this.disposed = true;
    this.stop();
  }
}
