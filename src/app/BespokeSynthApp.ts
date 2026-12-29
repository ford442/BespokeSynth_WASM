import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  publishRendererBreadcrumbs,
  type CaptureScreenshotOptions,
} from '../rendererMode';
import { downloadPatchState, getPatchStateJson, pickFile, pickPatchFile, readPatchFile } from '../patchState';
import { PatchStorage } from '../patchStorage';
import { persistUrlAudioPreference, isDebugRequested, type AudioBackendChoice } from '../audio/audioMode';
import { AudioController } from '../audio/audioController';
import type { AudioHealth } from '../audio/audioHealth';
import type { WorkletRingStats } from '../audio/workletRingBackend';
import { audioBackendLabel, type AudioStatus } from '../audio/audioStatus';
import { createModulePatchHost } from '../patch/moduleHost';
import { PatchSessionController, missingSamplesNotice } from '../patch/patchSession';
import { recoveryEnabled } from '../patch/startup';
import { bespokeWindow } from './browserWindow';
import { CanvasHost } from './canvasHost';
import type { CanvasSize } from './canvasSize';
import {
  InitProgressController,
  WEBGL2_INIT_STEPS,
  WEBGPU_INIT_STEPS,
  showReadyState,
} from './initProgress';
import { applyPostInitOptions, runInitSequence } from './initSequence';
import { installInputBridge } from './inputBridge';
import { createPatchStatusHelpers } from '../ui/patchPanel';
import { setupHeader } from '../ui/header';
import { setupFloatingRendererToggle, setupKeyboardShortcuts } from '../ui/rendererPanel';
import { setupAudioHealthHud } from '../ui/audioHealthHud';
import { setupGpuProfileHud } from '../ui/gpuProfileHud';
import { isGpuProfileRequested, readGpuPassTimings } from '../gpuProfile';
import { setupAudioStatusIndicator } from '../ui/audioStatusIndicator';
import { importStatusMessage, promptForAudioFile, restorePatchSamples } from '../samples/sampleIo';
import { tuningKindForFile } from '../samples/tuningIo';
import { writeShareUrl } from '../samples/patchShare';
import { importMidiFile } from '../clips/midiImport';
import { createTempoDialog, type TempoDialogHandle } from '../ui/midiImportDialog';
import { createExportDialog } from '../export/exportDialog';
import { setupParamOutline } from '../ui/paramOutline';
import { setupNoteEditorAnnouncer } from './noteEditor';
import { NotePreview } from './notePreview';
import { sharedAudioContext } from '../audio/sharedAudioContext';
import { setupPerformanceView, type PerformanceViewHandle } from '../ui/performanceView';
import { followReducedMotion } from './reducedMotion';
import { applyCableActivity, applyTheme, resolveCableActivity, resolveTheme } from '../appearance';
import { LiveInstrument } from './liveInstrument';
import type { ScriptPanelHandle } from '../ui/scriptPanel';
import { TakeRecorder } from '../recording/takeRecorder';
import { installTakeDropTarget } from '../recording/takeSampler';
import type { TakesPanelHandle } from '../ui/takesPanel';

/** How often the session notices edits, auto-saves and refreshes the recovery snapshot. */
const BACKGROUND_TICK_MS = 1500;

/**
 * The page's orchestrator: builds the pieces and wires them together. The work lives elsewhere -
 * `initSequence` (loading and initializing the module), `AudioController` (Play, backends, mic),
 * `CanvasHost` (size, renderer recovery, screenshots) and `PatchSessionController` (saving,
 * auto-save, recovery, share links, samples).
 */
export class BespokeSynthApp {
  private module: BespokeSynthModule | null = null;
  private readonly initProgress = new InitProgressController();
  private readonly patchStatusHelpers = createPatchStatusHelpers();
  private readonly notify = (message: string, durationMs?: number): void => {
    this.patchStatusHelpers.showPatchStatus(message, durationMs);
  };
  private readonly patchStorage = new PatchStorage();
  private refreshPatchList: (() => Promise<unknown>) | null = null;
  private readonly disposers: Array<() => void> = [];
  private scriptPanel: ScriptPanelHandle | null = null;
  private takesPanel: TakesPanelHandle | null = null;
  private performanceView: PerformanceViewHandle | null = null;
  private tempoDialog: TempoDialogHandle | null = null;

  readonly live = new LiveInstrument(() => this.module);
  private readonly notePreview = new NotePreview(() => this.module, sharedAudioContext);
  private readonly canvasHost = new CanvasHost({
    getModule: () => this.module,
    notify: this.notify,
    beforeFrame: () => this.syncAudioEngine(),
    onMidiFile: (file, at) => void this.importMidi(file, at),
  });
  private readonly audio = new AudioController({
    getModule: () => this.module,
    notify: this.notify,
    live: this.live,
  });
  /** Rec / Stop: takes of what plays, written to the Origin Private File System (src/recording/). */
  readonly recorder = new TakeRecorder({
    getModule: () => this.module,
    play: () => this.audio.play(),
    recordingSource: () => this.audio.recordingSource(),
    live: this.live,
    notify: this.notify,
    onTakeSaved: () => void this.takesPanel?.refresh(),
  });
  readonly patches = new PatchSessionController({
    host: createModulePatchHost(() => this.module),
    store: this.patchStorage,
    notify: this.notify,
    readFile: readPatchFile,
    confirm: (message) => window.confirm(message),
    onStoreChanged: () => void this.refreshPatchList?.(),
    recovery: recoveryEnabled(window.location.search),
  });

  getModule(): BespokeSynthModule | null {
    return this.module;
  }

  getScriptPanel(): ScriptPanelHandle | null {
    return this.scriptPanel;
  }

  getAudioBackendChoice(): AudioBackendChoice {
    return this.audio.choice;
  }

  getAudioStatus(): AudioStatus {
    return this.audio.getStatus();
  }

  getAudioRingStats(): WorkletRingStats | null {
    return this.audio.getRingStats();
  }

  /**
   * The playing engine's health: the worklet engine's while it plays (heapBytes and
   * mainThreadBlocks still describe the UI module), else the UI module's own.
   */
  getAudioHealth(): AudioHealth | null {
    return this.audio.getHealth();
  }

  /** Mirrors the worklet engine's beat, meters and scope samples into the UI module now. */
  syncAudioEngine(): void {
    this.audio.syncEngine();
  }

  getHostFrameCount(): number {
    return this.canvasHost.getFrameCount();
  }

  /** Frames that were actually drawn (a subset of the host frames: an idle canvas draws none). */
  getHostDrawnFrameCount(): number {
    return this.canvasHost.getDrawnFrameCount();
  }

  getFrameTimeStats() {
    return this.canvasHost.getFrameTimeStats();
  }

  /** Forces the next animation frame to draw. */
  requestRedraw(): void {
    this.canvasHost.requestRedraw();
  }

  async play(): Promise<void> {
    await this.audio.play();
  }

  /** Header Stop: also ends a take, before the transport stops so its tail is not silence. */
  stop(): void {
    if (this.recorder.state === 'recording') void this.recorder.stop();
    this.audio.stop();
  }

  async captureScreenshot(options: CaptureScreenshotOptions = {}): Promise<string | null> {
    return this.canvasHost.captureScreenshot(options);
  }

  async init(): Promise<void> {
    this.initProgress.markInitStart();
    console.log('Initializing BespokeSynth WASM...');
    persistUrlAudioPreference();

    this.canvasHost.attach();
    const { rendererBackend } = this.canvasHost;

    this.initProgress.setInitSteps(rendererBackend === 'webgl' ? WEBGL2_INIT_STEPS : WEBGPU_INIT_STEPS);
    this.initProgress.initializeProgressUI();
    this.initProgress.setupInitProgressCallback();

    this.setupPanels();

    const statusSubheader = document.querySelector('#status .status-subheader');
    if (statusSubheader) {
      statusSubheader.textContent =
        rendererBackend === 'webgl' ? 'Setting up WebGL2 and audio...' : 'Setting up WebGPU and audio...';
    }

    await runInitSequence({
      canvasHost: this.canvasHost,
      audio: this.audio,
      initProgress: this.initProgress,
      onModuleLoaded: (module) => {
        this.module = module;
        bespokeWindow.__bespoke_on_device_lost = () => this.canvasHost.handleDeviceLost();
        bespokeWindow.__bespoke_on_canvas_notice = (message) => this.notify(message, 5000);
        bespokeWindow.__bespoke_on_note_preview = (...note) => this.notePreview.hear(...note);
        bespokeWindow.__bespoke_on_samples_missing = () => void this.restoreMissingSamples();
        bespokeWindow.__bespoke_on_playback_requested = () => void this.audio.play();
      },
      onInitialized: () => this.completeInitialization(),
    });
  }

  getCanvasSize(): CanvasSize {
    return this.canvasHost.size;
  }

  /** The header (transport, patch name, File menu, Settings) and the audio status chip. */
  private setupPanels(): void {
    const { rendererBackend } = this.canvasHost;
    const confirmLeave = (reason: string): boolean => this.patches.confirmLeave(reason);

    const exportDialog = createExportDialog({
      getModule: () => this.module,
      getPatchName: () => this.patches.session.name,
      notify: this.notify,
    });

    const header = setupHeader({
      rendererBackend,
      audioBackendChoice: this.audio.choice,
      getModule: () => this.module,
      renderScale: this.canvasHost.renderScale,
      onRenderScale: (scale) => this.canvasHost.setRenderScale(scale),
      onScreenshot: () => void this.captureScreenshot(),
      confirmLeave,
      live: this.live,
      mic: this.audio.mic,
      patches: this.patches,
      patchStorage: this.patchStorage,
      recorder: this.recorder,
      runningEngine: () => this.audio.runningEngine(),
      notify: this.notify,
      onToggleMic: () => void this.audio.toggleMic(),
      onImportSample: () => void this.importSample(),
      onImportMidi: (returnFocus) => void this.pickMidi(returnFocus),
      onSharePatch: () => void this.shareCurrentPatch(),
      onDownloadPatch: () => {
        if (!this.module) return;
        downloadPatchState(this.module);
        this.patches.noteExported();
      },
      onLoadPatchFile: async () => {
        const file = await pickPatchFile();
        return file ? this.patches.loadFile(file) : false;
      },
      onExportAudio: (returnFocus) => exportDialog.open(returnFocus),
      onPerformanceView: (returnFocus) => this.performanceView?.open(returnFocus),
    });
    this.refreshPatchList = header.refreshPatchList;
    this.scriptPanel = header.scriptPanel;
    this.takesPanel = header.takesPanel;

    setupKeyboardShortcuts(rendererBackend, () => void this.captureScreenshot(), confirmLeave);

    const audioChoice = this.audio.choice;
    setupAudioStatusIndicator(
      this.audio.status,
      audioChoice.fallbackReason
        ? `${audioBackendLabel(audioChoice.backend)} is used because ${audioChoice.requested} is unavailable: ${audioChoice.fallbackReason}`
        : null,
    );
    this.audio.status.start();

    if (isGpuProfileRequested()) {
      setupGpuProfileHud(() => readGpuPassTimings(this.module));
    }
    if (isDebugRequested()) {
      setupFloatingRendererToggle(rendererBackend, confirmLeave);
      setupAudioHealthHud(
        () => this.getAudioHealth(),
        () => this.getAudioRingStats(),
      );
    }
  }

  /** Before the input bridge, so the P key is not also a canvas command. */
  private setupPerformanceView(): void {
    const app = document.getElementById('container');
    if (!app) return;
    const view = setupPerformanceView({
      getModule: () => this.module,
      play: () => void this.audio.play(),
      stop: () => this.stop(),
      notify: this.notify,
      app,
    });
    this.performanceView = view;
    this.disposers.push(() => view.dispose());
  }

  private completeInitialization(): void {
    const module = this.module;
    const canvas = this.canvasHost.canvas;
    if (!module || !canvas) return;
    this.initProgress.completeAllSteps();
    this.canvasHost.markInitialized();
    const backend = module._bespoke_get_renderer_backend() === 1 ? 'webgl' : 'webgpu';
    publishRendererBreadcrumbs(backend, this.canvasHost.rendererFallbackReason);
    showReadyState(backend, this.canvasHost.rendererFallbackReason);

    this.setupPerformanceView();
    installInputBridge(canvas, module, {
      onPlay: () => void this.audio.play(),
      onStop: () => this.stop(),
      piano: this.live.piano,
      onCanvasKey: canvas.parentElement ? setupNoteEditorAnnouncer(canvas.parentElement, () => this.module) : undefined,
    });
    this.canvasHost.startRenderLoop();
    this.canvasHost.installExtras(canvas);
    followReducedMotion(module);
    applyCableActivity(module, resolveCableActivity());
    applyTheme(module, resolveTheme());
    if (canvas.parentElement) setupParamOutline(canvas.parentElement, () => this.module);
    this.disposers.push(installTakeDropTarget(canvas, () => this.module, this.notify));

    applyPostInitOptions({
      module,
      canvasHost: this.canvasHost,
      audio: this.audio,
      live: this.live,
      patches: this.patches,
      scriptPanel: this.scriptPanel,
      notify: this.notify,
    });
    this.startPatchBackground();
    this.canvasHost.handlePendingContextLoss();
  }

  /**
   * The timer that notices edits, auto-saves and keeps the recovery snapshot current, and the page
   * lifecycle hooks around it: flush when the tab is hidden, warn before unsaved work is discarded.
   */
  private startPatchBackground(): void {
    const timer = window.setInterval(() => void this.patches.tick(), BACKGROUND_TICK_MS);
    this.disposers.push(() => window.clearInterval(timer));

    const onVisibility = () => {
      if (document.visibilityState === 'hidden') void this.patches.flush();
    };
    document.addEventListener('visibilitychange', onVisibility);
    this.disposers.push(() => document.removeEventListener('visibilitychange', onVisibility));

    const onBeforeUnload = (event: BeforeUnloadEvent) => {
      if (!this.patches.shouldBlockUnload()) return;
      // The browser shows its own wording; setting returnValue is what makes it ask.
      event.preventDefault();
      event.returnValue = '';
    };
    window.addEventListener('beforeunload', onBeforeUnload);
    this.disposers.push(() => window.removeEventListener('beforeunload', onBeforeUnload));
  }

  private async importSample(): Promise<void> {
    if (!this.module) return;
    const result = await promptForAudioFile(this.module);
    if (result.name === undefined) return; // the picker was dismissed
    if (tuningKindForFile(result.name)) {
      this.notify(result.sampleId >= 0 ? `Tuning: ${result.name}` : `Tuning rejected: ${result.name}`);
      return;
    }
    this.notify(importStatusMessage(result.name, result), result.persisted ? undefined : 6000);
  }

  private async pickMidi(returnFocus: HTMLElement): Promise<void> {
    const file = await pickFile('.mid,.midi,.smf,audio/midi,audio/x-midi');
    if (file) await this.importMidi(file, undefined, returnFocus);
  }

  /** Adds a MIDI file's clips, after asking about its tempo; `at` is a canvas point. */
  async importMidi(file: File, at?: { x: number; y: number }, returnFocus?: HTMLElement): Promise<number> {
    return importMidiFile(
      file,
      {
        getModule: () => this.module,
        notify: this.notify,
        askTempo: (question) => {
          this.tempoDialog ??= createTempoDialog();
          return this.tempoDialog.ask(question, returnFocus ?? this.canvasHost.canvas);
        },
      },
      at,
    );
  }

  /** Samples the graph wants back after the store evicted them (e.g. undo of a deleted sampler). */
  private async restoreMissingSamples(): Promise<void> {
    const module = this.module;
    if (!module) return;
    const hashes = JSON.parse(module.UTF8ToString(module._bespoke_take_missing_samples())) as string[];
    if (hashes.length === 0) return;
    const { missing } = await restorePatchSamples(module, hashes);
    if (missing.length > 0) this.notify(`Could not restore${missingSamplesNotice(missing)}`, 6000);
    if (this.module === module) module._bespoke_samples_restored();
  }

  private async shareCurrentPatch(): Promise<void> {
    if (!this.module) return;
    const url = await writeShareUrl(getPatchStateJson(this.module));
    try {
      await navigator.clipboard.writeText(url);
      this.notify('Share URL copied');
    } catch {
      this.notify('Share URL updated');
    }
  }

  /** Called from `pagehide`: the last chance to write the recovery snapshot; tears down unless the page is cached. */
  handlePageHide(persisted: boolean): void {
    void this.patches.flush();
    if (!persisted) this.shutdown();
  }

  shutdown(): void {
    // The snapshot's JSON is read synchronously, before the module goes away.
    void this.patches.flush();
    this.disposers.splice(0).forEach((dispose) => dispose());
    delete bespokeWindow.__bespoke_on_device_lost;
    this.notePreview.stop();
    delete bespokeWindow.__bespoke_on_canvas_notice;
    delete bespokeWindow.__bespoke_on_note_preview;
    delete bespokeWindow.__bespoke_on_samples_missing;
    delete bespokeWindow.__bespoke_on_playback_requested;
    this.recorder.dispose();
    this.audio.dispose();
    this.canvasHost.dispose();
    this.module?._bespoke_shutdown();
  }
}
