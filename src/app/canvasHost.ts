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
import { installStrayDropGuard } from './dropGuard';

export interface CanvasHostOptions {
  getModule: () => BespokeSynthModule | null;
  /** A user-visible status line (toast). */
  notify: (message: string, durationMs?: number) => void;
  /** Runs before every frame (mirrors the worklet engine's beat and meters into the UI module). */
  beforeFrame: () => void;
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
  // Logical (CSS) canvas size in step with canvas.width/height, which is
  // sized in physical (devicePixelRatio-scaled) pixels for HiDPI sharpness.
  // The WASM side does all layout/hit-testing math in logical pixels.
  cssWidth = 800;
  cssHeight = 600;

  private readonly options: CanvasHostOptions;
  private renderLoop: RenderLoopHandle | null = null;
  private readonly frameTimes = new FrameTimeMonitor();
  private initialized = false;
  // A context lost before init completes: bespoke_reinit_renderer needs a finished init.
  private pendingContextLoss: RendererBackend | null = null;
  private recovering = false;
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
    const onResize = () => this.resize();
    window.addEventListener('resize', onResize);
    this.disposers.push(() => window.removeEventListener('resize', onResize));
    // The header wraps when controls overflow, which resizes the canvas area without a window resize.
    if (typeof ResizeObserver === 'function' && canvas.parentElement) {
      const observer = new ResizeObserver(onResize);
      observer.observe(canvas.parentElement);
      this.disposers.push(() => observer.disconnect());
    }
    this.watchDevicePixelRatio();

    this.disposers.push(
      installStrayDropGuard(document, {
        getDropTarget: () => this.canvas,
        onStrayDrop: () => this.options.notify('Drop files onto the canvas to import them', 4000),
      }),
    );
    return canvas;
  }

  resize(): void {
    if (!this.canvas) return;

    const container = this.canvas.parentElement;
    if (container) {
      this.cssWidth = container.clientWidth || 1;
      this.cssHeight = container.clientHeight || 1;

      // Size the backing store in physical pixels so rendering is sharp on
      // HiDPI displays; #canvas is styled at width/height:100% so the on-page
      // display size tracks the container regardless of this attribute.
      const dpr = window.devicePixelRatio || 1;
      this.canvas.width = Math.max(1, Math.round(this.cssWidth * dpr));
      this.canvas.height = Math.max(1, Math.round(this.cssHeight * dpr));

      const module = this.options.getModule();
      if (this.initialized && module) {
        module._bespoke_resize(this.cssWidth, this.cssHeight);
      }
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
    installSampleDropTarget(canvas, this.options.getModule, (message) => this.options.notify(message));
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

    const moduleWithCanvas = this.options.getModule() as (BespokeSynthModule & { canvas?: HTMLCanvasElement }) | null;
    if (moduleWithCanvas) {
      moduleWithCanvas.canvas = replacement;
    }
  }

  /**
   * WebGPU device-lost callback (GPU driver reset, GPUDevice.destroy(), tab discard). The device
   * is unrecoverable, so the renderer moves to WebGL2 on a fresh canvas; the patch, audio and undo
   * history stay as they are.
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
    const delaysMs = [0, 500, 2000];
    for (const delay of delaysMs) {
      if (delay) await new Promise((resolve) => window.setTimeout(resolve, delay));
      const module = this.options.getModule();
      if (!module || !this.canvas) break;
      this.replaceCanvasElement();
      this.resize();
      if (module._bespoke_reinit_renderer(1) !== 0) continue;

      const canvas = this.canvas;
      installCanvasInput(canvas, module);
      this.installExtras(canvas);
      module._bespoke_resize(this.cssWidth, this.cssHeight);
      this.rendererBackend = 'webgl';
      this.rendererFallbackReason =
        lost === 'webgpu' ? 'WebGPU device lost; switched to WebGL2' : 'WebGL2 context lost; restored on a new context';
      publishRendererBreadcrumbs('webgl', this.rendererFallbackReason);
      // A restored WebGL2 context is not a WebGPU fallback; only a lost WebGPU device is.
      updateRendererStatus('webgl', lost === 'webgpu' ? this.rendererFallbackReason : null);
      const rendererSelect = document.getElementById('rendererSelect') as HTMLSelectElement | null;
      if (rendererSelect) rendererSelect.value = 'webgl';
      this.startRenderLoop();
      this.recovering = false;
      console.warn(this.rendererFallbackReason);
      this.options.notify(`Graphics: ${this.rendererFallbackReason}`, 6000);
      return;
    }
    this.showRecoverableError(
      'Graphics Device Lost',
      'The GPU connection was lost (driver reset or tab suspended) and could not be restored. Reload to continue.',
    );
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
