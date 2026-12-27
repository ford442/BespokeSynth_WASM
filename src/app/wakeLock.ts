/**
 * Keeps the screen on while it is wanted (Screen Wake Lock API). The browser drops the lock when
 * the tab is hidden, so it is asked for again when the tab comes back. Without the API, or when the
 * browser refuses (low battery), nothing happens.
 */

interface Sentinel {
  release(): Promise<void>;
  addEventListener(type: 'release', listener: () => void): void;
}

export interface WakeLockHost {
  request: (() => Promise<Sentinel>) | null;
  isVisible: () => boolean;
}

function browserHost(): WakeLockHost {
  // Missing in insecure contexts and older browsers, whatever the DOM types say.
  const wakeLock = (navigator as { wakeLock?: { request(type: 'screen'): Promise<Sentinel> } }).wakeLock;
  return {
    request: wakeLock ? () => wakeLock.request('screen') : null,
    isVisible: () => document.visibilityState === 'visible',
  };
}

export class ScreenWakeLock {
  private wanted = false;
  private asking = false;
  private held: Sentinel | null = null;
  private readonly host: WakeLockHost;

  constructor(host: WakeLockHost = browserHost()) {
    this.host = host;
  }

  isHeld(): boolean {
    return this.held !== null;
  }

  /** Free to call repeatedly: only a change asks the browser for anything. */
  setWanted(wanted: boolean): void {
    if (this.wanted === wanted) return;
    this.wanted = wanted;
    this.update();
  }

  /** The page became visible or hidden. */
  update(): void {
    if (!this.wanted) {
      const held = this.held;
      this.held = null;
      if (held) void held.release().catch(() => undefined);
      return;
    }
    if (this.held || this.asking || !this.host.request || !this.host.isVisible()) return;
    this.asking = true;
    this.host
      .request()
      .then(
        (sentinel) => {
          this.held = sentinel;
          sentinel.addEventListener('release', () => {
            if (this.held === sentinel) this.held = null;
          });
        },
        () => undefined,
      )
      .finally(() => {
        this.asking = false;
        // It may have stopped being wanted while the browser was thinking.
        if (!this.wanted) this.update();
      })
      .catch(() => undefined);
  }
}
