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
    }
  }

  stop(): void {
    this.handle?.stop();
    this.handle = null;
  }

  dispose(): void {
    this.disposed = true;
    this.stop();
  }
}
