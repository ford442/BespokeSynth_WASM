import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  publishRendererBreadcrumbs,
  captureCanvasScreenshot,
  downloadScreenshot,
  isRenderTestRequested,
  resolveRendererBackend,
  type CaptureScreenshotOptions,
  type RendererBackend,
} from '../rendererMode';
import { installSampleDropTarget } from '../samples/sampleIo';
import { updateRendererStatus } from './initProgress';
import { installCanvasInput } from './inputBridge';
import { startRenderLoop, type RenderLoopHandle } from './renderLoop';
import { FrameTimeMonitor, type FrameTimeStats } from './frameTime';
import { resolveGpuPowerPreference, setStoredGpuPreference } from '../gpuPower';
import { recoveryAttempts, recoveryReason, WEBGPU_RESTORE_TIMEOUT_MS } from './rendererRecovery';
import { bespokeWindow } from './browserWindow';
import { installStrayDropGuard } from './dropGuard';
import { computeCanvasSize, deviceBoxAgrees, type CanvasSize, type PixelSize } from './canvasSize';
import {
  resolveRenderScale,
  resolveRenderScalePreference,
  setStoredRenderScale,
  type RenderScale,
} from '../renderScale';

export interface CanvasHostOptions {
  getModule: () => BespokeSynthModule | null;
  /** A user-visible status line (toast). */
  notify: (message: string, durationMs?: number) => void;
  /** Runs before every frame (mirrors the worklet engine's beat and meters into the UI module). */
  beforeFrame: () => void;
  /** A MIDI file was dropped at a canvas point (CSS pixels). */
  onMidiFile: (file: File, at: { x: number; y: number }) => void;
}

/**
 * The `#canvas` element and everything that keeps it presentable: size and devicePixelRatio, the
 * render loop, recovery from a lost GPU device or WebGL2 context (a fresh canvas, the patch kept),
 * screenshots, and the guard against stray file drops that would navigate away from the page.
 */
export class CanvasHost {
  canvas: HTMLCanvasElement | null = null;
  rendererBackend: RendererBackend = resolveRendererBackend();
  rendererFallbackReason: string | null = null;
  // The WASM side lays out and hit-tests in CSS pixels; canvas.width/height are physical pixels.
  size: CanvasSize = { cssWidth: 800, cssHeight: 600, pixelWidth: 800, pixelHeight: 600, pixelRatio: 1 };
  renderScale: RenderScale = resolveRenderScalePreference();

  private readonly options: CanvasHostOptions;
  private renderLoop: RenderLoopHandle | null = null;
  private readonly frameTimes = new FrameTimeMonitor();
  private initialized = false;
  private sizeObserver: ResizeObserver | null = null;
  /** The canvas box in physical pixels, and the layout it was measured in. */
  private deviceBox: (PixelSize & { ratio: number; cssWidth: number; cssHeight: number }) | null = null;
  // A context lost before init completes: bespoke_reinit_renderer needs a finished init.
  private pendingContextLoss: RendererBackend | null = null;
  private recovering = false;
  /** When the WebGPU device was last lost (performance.now()): twice within a minute is too often. */
  private lastDeviceLoss: number | null = null;
  private readonly disposers: Array<() => void> = [];

  constructor(options: CanvasHostOptions) {
    this.options = options;
  }

  /** Finds the canvas and starts tracking its container's size. Throws when the page has none. */
  attach(): HTMLCanvasElement {
    const canvas = document.getElementById('canvas') as HTMLCanvasElement | null;
    if (!canvas) throw new Error('Canvas element not found');
    this.canvas = canvas;

    this.resize();
    this.observeCanvasSize(canvas);
    this.disposers.push(() => this.sizeObserver?.disconnect());
    this.watchDevicePixelRatio();

    this.disposers.push(
      installStrayDropGuard(document, {
        getDropTarget: () => this.canvas,
        onStrayDrop: () => this.options.notify('Drop files onto the canvas to import them', 4000),
      }),
    );
    return canvas;
  }

  /**
   * Gives the canvas its backing size and tells the module, once per change: assigning
   * canvas.width or height clears the canvas even when the value is the same.
   */
  resize(): void {
    const canvas = this.canvas;
    const container = canvas?.parentElement;
    if (!canvas || !container) return;

    const module = this.options.getModule();
    const ratio = window.devicePixelRatio || 1;
    const cssWidth = container.clientWidth || 1;
    const cssHeight = container.clientHeight || 1;
    // The observed box is stale between a layout or ratio change and the next observer callback.
    const box = this.deviceBox;
    const boxIsCurrent = box?.ratio === ratio && box.cssWidth === cssWidth && box.cssHeight === cssHeight;
    const size = computeCanvasSize({
      cssWidth,
      cssHeight,
      devicePixelRatio: ratio,
      deviceBox: boxIsCurrent ? box : null,
      scale: resolveRenderScale(this.renderScale, ratio, isCoarsePointer()),
      maxDimension: module?._bespoke_get_max_canvas_size() ?? 0,
    });

    if (canvas.width !== size.pixelWidth) canvas.width = size.pixelWidth;
    if (canvas.height !== size.pixelHeight) canvas.height = size.pixelHeight;
    const previous = this.size;
    this.size = size;
    const changed = (Object.keys(size) as Array<keyof CanvasSize>).some((key) => size[key] !== previous[key]);
    if (changed && this.initialized && module) this.sendSize(module);
  }

  /** The one call that tells C++ the size: layout in CSS pixels, and the exact backing store. */
  sendSize(module: BespokeSynthModule): void {
    const { cssWidth, cssHeight, pixelWidth, pixelHeight, pixelRatio } = this.size;
    module._bespoke_resize(cssWidth, cssHeight, pixelWidth, pixelHeight, pixelRatio);
  }

  /** Applies at once and is remembered; `?scale=` still wins on the next load. */
  setRenderScale(scale: RenderScale): void {
    this.renderScale = scale;
    setStoredRenderScale(scale);
    this.resize();
  }

  /**
   * The canvas area changes with the window, but also when the wrapping header grows, so the canvas
   * itself is watched. `device-pixel-content-box` (Chromium, Firefox) also reports the box in
   * physical pixels as the browser snapped it; elsewhere (Safari) CSS size times ratio has to do.
   */
  private observeCanvasSize(canvas: HTMLCanvasElement): void {
    this.sizeObserver?.disconnect();
    this.deviceBox = null;
    if (typeof ResizeObserver !== 'function') return;
    this.sizeObserver = new ResizeObserver((entries) => {
      const entry = entries[entries.length - 1];
      const container = canvas.parentElement;
      // Absent at runtime where the box is not supported, whatever the DOM typings say.
      const boxes = entry.devicePixelContentBoxSize as readonly ResizeObserverSize[] | undefined;
      if (boxes?.length && container) {
        const box = { width: boxes[0].inlineSize, height: boxes[0].blockSize };
        const ratio = window.devicePixelRatio || 1;
        this.deviceBox = deviceBoxAgrees(box, entry.contentRect, ratio)
          ? { ...box, ratio, cssWidth: container.clientWidth || 1, cssHeight: container.clientHeight || 1 }
          : null;
      }
      this.resize();
    });
    try {
      this.sizeObserver.observe(canvas, { box: 'device-pixel-content-box' });
    } catch {
      this.sizeObserver.observe(canvas);
    }
  }

  /**
   * Moving the window to a monitor with another devicePixelRatio fires no resize; a
   * `(resolution: Xdppx)` query that stops matching does. Re-armed for the new ratio each time.
   */
  private watchDevicePixelRatio(): void {
    if (typeof window.matchMedia !== 'function') return;
    let query: MediaQueryList | null = null;
    const onChange = () => {
      this.resize();
      arm();
    };
    const arm = () => {
      query?.removeEventListener('change', onChange);
      query = window.matchMedia(`(resolution: ${window.devicePixelRatio || 1}dppx)`);
      query.addEventListener('change', onChange, { once: true });
    };
    arm();
    this.disposers.push(() => query?.removeEventListener('change', onChange));
  }

  shouldPreserveWebGLDrawingBuffer(): boolean {
    const params = new URLSearchParams(window.location.search);
    const explicit = params.get('renderer')?.toLowerCase();
    return explicit === 'webgl' || explicit === 'webgl2' || params.has('webgl') || isRenderTestRequested();
  }

  /** Init finished: resizes now reach the module, and a context lost during init can be handled. */
  markInitialized(): void {
    this.initialized = true;
    // The GPU's size limit is known only now, and the window may have changed during init.
    this.resize();
    const module = this.options.getModule();
    if (module) this.sendSize(module);
  }

  /** Handles a context lost while init was still running (call once the host loop is up). */
  handlePendingContextLoss(): void {
    const module = this.options.getModule();
    const lost = this.pendingContextLoss;
    this.pendingContextLoss = null;
    // Only if init still runs on the backend that was lost (a failed init already fell back).
    if (lost && module?._bespoke_get_renderer_backend() === (lost === 'webgl' ? 1 : 0)) {
      this.handleContextLost(lost);
    }
  }

  get isInitialized(): boolean {
    return this.initialized;
  }

  // ---- render loop ---------------------------------------------------------------------------

  startRenderLoop(): void {
    const module = this.options.getModule();
    if (!this.canvas || !module) return;
    this.renderLoop?.stop();
    this.renderLoop = startRenderLoop({
      module,
      canvas: this.canvas,
      beforeFrame: this.options.beforeFrame,
      onDraw: (ms) => {
        this.frameTimes.record(ms);
        if (this.frameTimes.shouldEscalate()) this.suggestHighPerformanceGpu();
      },
      onError: (error) => {
        this.renderLoop = null;
        const detail = error instanceof Error ? error.message : String(error);
        this.showRecoverableError('Renderer Stopped', `The render loop hit an error (${detail}). Reload to continue.`);
      },
    });
  }

  stopRenderLoop(): void {
    this.renderLoop?.stop();
    this.renderLoop = null;
  }

  get hasRenderLoop(): boolean {
    return this.renderLoop !== null;
  }

  getFrameCount(): number {
    return this.renderLoop?.getFrameCount() ?? 0;
  }

  /** Frames the loop actually drew (idle animation frames draw nothing). */
  getDrawnFrameCount(): number {
    return this.renderLoop?.getDrawnCount() ?? 0;
  }

  getFrameTimeStats(): FrameTimeStats {
    return this.frameTimes.stats();
  }

  /** The next animation frame draws, whatever the module thinks changed. */
  requestRedraw(): void {
    this.renderLoop?.requestRedraw();
  }

  /**
   * Drawn frames were slow on the low-power GPU for several windows in a row: remember that the
   * high-performance one is wanted (it applies when the renderer is created, i.e. on the next load).
   * The page is never reloaded behind the user's back.
   */
  private suggestHighPerformanceGpu(): void {
    if (resolveGpuPowerPreference() === 'high') return;
    setStoredGpuPreference('high');
    const stats = this.frameTimes.stats();
    console.warn(`Drawing is slow on the low-power GPU (p95 ${stats.p95Ms.toFixed(1)} ms); high performance is chosen next load`);
    this.options.notify('Drawing is slow on the low-power GPU. Reload to use the high-performance GPU.', 8000);
  }

  // ---- per-canvas hooks and renderer recovery ---------------------------------------------------

  /** Per-element hooks that a replacement canvas needs again (input lives on the element). */
  installExtras(canvas: HTMLCanvasElement): void {
    installSampleDropTarget(
      canvas,
      this.options.getModule,
      (message) => this.options.notify(message),
      this.options.onMidiFile,
    );
    // WebGL2 context loss (GPU reset, too many contexts): the app recovers on a fresh canvas.
    canvas.addEventListener('webglcontextlost', (event) => {
      event.preventDefault();
      if (canvas === this.canvas) this.handleContextLost('webgl');
    });
  }

  private replaceCanvasElement(): void {
    if (!this.canvas?.parentElement) return;

    const parent = this.canvas.parentElement;
    // A clone keeps the id, name, tab stop and fallback text, and has no context yet.
    const replacement = this.canvas.cloneNode(true) as HTMLCanvasElement;
    replacement.width = this.canvas.width;
    replacement.height = this.canvas.height;
    parent.replaceChild(replacement, this.canvas);
    this.canvas = replacement;
    this.observeCanvasSize(replacement);

    const moduleWithCanvas = this.options.getModule() as (BespokeSynthModule & { canvas?: HTMLCanvasElement }) | null;
    if (moduleWithCanvas) {
      moduleWithCanvas.canvas = replacement;
    }
  }

  /**
   * WebGPU device-lost callback (GPU driver reset, GPUDevice.destroy(), tab discard). That device
   * is gone for good, so the renderer is rebuilt on a fresh canvas (`recoveryAttempts`); the patch,
   * audio and undo history stay as they are.
   */
  handleDeviceLost(): void {
    console.error('WebGPU device lost');
    this.handleContextLost('webgpu');
  }

  private handleContextLost(backend: RendererBackend): void {
    if (!this.initialized) {
      this.pendingContextLoss = backend;
      return;
    }
    if (this.recovering) return;
    this.recovering = true;
    this.stopRenderLoop();
    // Leave the device-lost callback (and the C++ context that raised it) before tearing it down.
    window.setTimeout(() => void this.recoverRenderer(backend), 0);
  }

  private async recoverRenderer(lost: RendererBackend): Promise<void> {
    const now = performance.now();
    const attempts = recoveryAttempts(lost, now, this.lastDeviceLoss);
    if (lost === 'webgpu') this.lastDeviceLoss = now;

    for (const { backend, delayMs } of attempts) {
      if (delayMs) await new Promise((resolve) => window.setTimeout(resolve, delayMs));
      const module = this.options.getModule();
      if (!module || !this.canvas) break;
      // A canvas keeps its first context type, and a lost context: every attempt needs a new one.
      this.replaceCanvasElement();
      this.resize();
      this.sendSize(module);
      const restored =
        backend === 'webgpu' ? await this.restoreWebGPU(module) : module._bespoke_reinit_renderer(1) === 0;
      if (!restored) continue;

      const canvas = this.canvas;
      installCanvasInput(canvas, module);
      this.installExtras(canvas);
      // Again with the new context's size limit.
      this.resize();
      const reason = recoveryReason(lost, backend);
      this.rendererFallbackReason = reason;
      this.showActiveBackend(backend);
      // Only a move from WebGPU to WebGL2 is a fallback; a renderer restored on its own backend is not.
      updateRendererStatus(backend, lost === backend ? null : reason);
      this.startRenderLoop();
      this.recovering = false;
      console.warn(reason);
      this.options.notify(`Graphics: ${reason}`, 6000);
      return;
    }
    this.showRecoverableError(
      'Graphics Device Lost',
      'The GPU connection was lost (driver reset or tab suspended) and could not be restored. Reload to continue.',
    );
  }

  /** Rebuilds the renderer on a new WebGPU device; false when that fails or takes too long. */
  private async restoreWebGPU(module: BespokeSynthModule): Promise<boolean> {
    let settle: (status: number) => void = () => undefined;
    const finished = new Promise<number>((resolve) => {
      settle = resolve;
    });
    bespokeWindow.__bespoke_on_init_complete = settle;
    // The render loop is stopped, and adapter and device callbacks only run while events are pumped.
    const pump = window.setInterval(() => module._bespoke_process_events(), 50);
    const timeout = window.setTimeout(() => settle(-1), WEBGPU_RESTORE_TIMEOUT_MS);
    try {
      return module._bespoke_reinit_renderer(0) === 1 && (await finished) === 0;
    } finally {
      window.clearInterval(pump);
      window.clearTimeout(timeout);
      delete bespokeWindow.__bespoke_on_init_complete;
    }
  }

  /** The renderer in use, as the page shows it: breadcrumbs and the Settings rows that depend on it. */
  showActiveBackend(backend: RendererBackend): void {
    this.rendererBackend = backend;
    publishRendererBreadcrumbs(backend, this.rendererFallbackReason);
    const rendererSelect = document.getElementById('rendererSelect') as HTMLSelectElement | null;
    if (rendererSelect) rendererSelect.value = backend;
    const debugSelect = document.getElementById('webglDebugSelect') as HTMLSelectElement | null;
    if (debugSelect) debugSelect.disabled = backend !== 'webgl';
  }

  showRecoverableError(header: string, detail: string): void {
    const statusEl = document.getElementById('status');
    const headerEl = statusEl?.querySelector('.status-header');
    const subheaderEl = statusEl?.querySelector('.status-subheader');
    if (statusEl) {
      statusEl.classList.remove('hidden');
      statusEl.classList.add('error');
    }
    if (headerEl) headerEl.textContent = header;
    if (subheaderEl) subheaderEl.textContent = detail;
    if (statusEl && !statusEl.querySelector('.init-recovery')) {
      const recovery = document.createElement('div');
      recovery.className = 'init-recovery';
      recovery.innerHTML = '<button type="button" class="btn init-retry-btn">Reload</button>';
      recovery.querySelector('.init-retry-btn')?.addEventListener('click', () => {
        window.location.reload();
      });
      statusEl.appendChild(recovery);
    }
  }

  async captureScreenshot(options: CaptureScreenshotOptions = {}): Promise<string | null> {
    if (!this.canvas) return null;
    try {
      const dataUrl = await captureCanvasScreenshot(this.canvas, this.options.getModule(), options);
      if (!options.x && !options.y && !options.width && !options.height) {
        downloadScreenshot(dataUrl);
      }
      return dataUrl;
    } catch (error) {
      console.error('Screenshot capture failed:', error);
      return null;
    }
  }

  dispose(): void {
    this.disposers.splice(0).forEach((dispose) => dispose());
    this.stopRenderLoop();
    this.initialized = false;
  }
}

function isCoarsePointer(): boolean {
  return typeof window.matchMedia === 'function' && window.matchMedia('(pointer: coarse)').matches;
}
