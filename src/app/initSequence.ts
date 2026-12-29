import type { BespokeSynthModule } from '../../wasm/types/bespoke-synth';
import {
  getRenderTestScene,
  isPixelFontRequested,
  publishRendererBreadcrumbs,
} from '../rendererMode';
import { loadBundledLayout } from '../patchState';
import { isAudioWorkletPocRequested } from '../audio/audioMode';
import { resolveGpuPowerPreference } from '../gpuPower';
import { colorModeCode, resolveColorMode } from '../colorMode';
import { isGpuProfileRequested } from '../gpuProfile';
import { ASSUMED_SAMPLE_RATE, SharedAudioContext } from '../audio/sharedAudioContext';
import type { AudioController } from '../audio/audioController';
import type { PatchSessionController } from '../patch/patchSession';
import { recoveryRequested } from '../patch/startup';
import { bespokeWindow } from './browserWindow';
import { withCStrings } from './wasmStrings';
import { loadWasmModule } from './wasmLoader';
import { showErrorState, showWebGpuUnavailableState, type InitProgressController } from './initProgress';
import type { CanvasHost } from './canvasHost';
import type { LiveInstrument } from './liveInstrument';
import type { ScriptPanelHandle } from '../ui/scriptPanel';

/** `?patch=<name>` loads one of the patches shipped in the resource pack. */
export const BUNDLED_PATCHES: Record<string, string> = {
  starter: 'savestate/wasm-starter.bsk',
  drumkit: 'savestate/wasm-drumkit.bsk',
};

const STATE_POLL_MS = 50;
const ASYNC_INIT_TIMEOUT_MS = 60000;

export interface InitSequenceContext {
  canvasHost: CanvasHost;
  audio: AudioController;
  initProgress: InitProgressController;
  /** The module exists: the app keeps it and installs the hooks C++ calls back into. */
  onModuleLoaded: (module: BespokeSynthModule) => void;
  /** Init succeeded (synchronously or after the async WebGPU setup). */
  onInitialized: (module: BespokeSynthModule) => void;
}

const WEBGPU_STATE_TO_STEP: Record<number, string> = {
  0: 'wasm_load',
  1: 'webgpu_instance',
  2: 'webgpu_adapter',
  3: 'renderer_pipelines',
  4: 'audio_init',
  5: 'controls_create',
};

const WEBGL_STATE_TO_STEP: Record<number, string> = {
  0: 'wasm_load',
  6: 'webgl_context',
  7: 'webgl_capabilities',
  3: 'renderer_pipelines',
  4: 'audio_init',
  5: 'controls_create',
};

/** Loads the WASM module and runs `bespoke_init` to completion; failures end in the error or WebGPU-unavailable notice. */
export async function runInitSequence(ctx: InitSequenceContext): Promise<void> {
  const { canvasHost, audio, initProgress } = ctx;
  const canvas = canvasHost.canvas;
  if (!canvas) throw new Error('Canvas element not found');

  try {
    initProgress.setActiveStep('wasm_load');
    const module = await loadWasmModule(canvas);
    initProgress.completeStep('wasm_load');
    console.log('WASM module loaded successfully');
    ctx.onModuleLoaded(module);

    const backendCode = canvasHost.rendererBackend === 'webgl' ? 1 : 0;
    module._bespoke_set_renderer_backend(backendCode);
    // Low power unless asked for (?gpu=high, or stored after slow frames): the canvas redraws only on change.
    module._bespoke_set_gpu_power_preference(resolveGpuPowerPreference() === 'high' ? 1 : 0);
    // ?color=p3|hdr: read when the WebGPU surface is configured; WebGL2 stays sRGB.
    module._bespoke_set_color_mode(colorModeCode(resolveColorMode()));
    // ?gpuProfile=1: timestamp-query is requested only then (and only if the adapter has it).
    module._bespoke_set_gpu_profiling(isGpuProfileRequested() ? 1 : 0);
    // Persists across the WebGL2 retry: the font mode lives outside the renderer.
    module._bespoke_set_font_mode(isPixelFontRequested() ? 1 : 0);
    // Spawn-menu descriptions and hover tooltips follow the browser language (English fallback).
    withCStrings(module, [navigator.language], (tag) => module._bespoke_set_help_locale(tag));
    module._bespoke_set_webgl_preserve_drawing_buffer(canvasHost.shouldPreserveWebGLDrawingBuffer() ? 1 : 0);
    publishRendererBreadcrumbs(canvasHost.rendererBackend, canvasHost.rendererFallbackReason);

    // No AudioContext exists yet: browsers warn about one made before a gesture, and it can hold the
    // output device. The bundled kit decodes at an assumed rate; the first backend that starts
    // (Play) creates the one shared context and hands its real rate to the module, which resamples
    // what was already decoded (SampleStore::convertResidentTo).
    if (!SharedAudioContext.supported()) {
      audio.status.noteDeviceError('Web Audio (AudioContext) is not available in this browser');
    }
    const sampleRate = ASSUMED_SAMPLE_RATE;
    const bufferSize = 512;
    const statePollInterval = window.setInterval(() => {
      pollInitState(module, ctx);
    }, STATE_POLL_MS);

    try {
      let result = 1;
      try {
        // The exact backing size first: init configures the surface with it.
        canvasHost.sendSize(module);
        result = module._bespoke_init(canvasHost.size.cssWidth, canvasHost.size.cssHeight, sampleRate, bufferSize);
        if (result !== 0 && result !== 1) {
          throw new Error(`Initialization failed: ${getInitErrorMessage(module, result)} (code: ${result})`);
        }
        if (result === 1) {
          await awaitAsyncInitCompletion(module, ctx, statePollInterval);
          ctx.onInitialized(module);
          const elapsed = ((performance.now() - initProgress.getInitStartTime()) / 1000).toFixed(2);
          console.log(`BespokeSynth initialized successfully in ${elapsed}s`);
        }
      } catch (initError) {
        // Synchronous (-4: no surface or no navigator.gpu), thrown and asynchronous WebGPU
        // failures. WebGL2 is opt-in, so nothing is retried here: the user is told WebGPU is
        // unavailable and can enable WebGL2 from the notice (or `?webgl2=1`).
        if (canvasHost.rendererBackend === 'webgpu') {
          console.error('WebGPU initialization failed:', initError);
          showWebGpuUnavailableState(initError instanceof Error ? initError.message : 'WebGPU failed to start.');
          return;
        }
        throw initError;
      }
      if (result === 0) {
        initProgress.completeAllSteps();
        ctx.onInitialized(module);
        console.log('BespokeSynth initialized successfully (sync)');
      }
    } finally {
      // Every exit, including an unexpected code: otherwise process_events runs every 50 ms forever.
      clearInterval(statePollInterval);
    }
  } catch (error) {
    console.error('Failed to initialize BespokeSynth:', error);
    showErrorState(error instanceof Error ? error.message : 'Unknown error');
  }
}

let isProcessingEvents = false;

function pollInitState(module: BespokeSynthModule, ctx: InitSequenceContext): void {
  if (!isProcessingEvents) {
    isProcessingEvents = true;
    try {
      module._bespoke_process_events();
    } finally {
      isProcessingEvents = false;
    }
  }

  const { initProgress, canvasHost } = ctx;
  const state = module._bespoke_get_init_state();
  const stateToStep = canvasHost.rendererBackend === 'webgl' ? WEBGL_STATE_TO_STEP : WEBGPU_STATE_TO_STEP;
  const currentMappedStep = stateToStep[state];
  const currentStepIndex = currentMappedStep
    ? initProgress.getInitSteps().findIndex((s) => s.id === currentMappedStep)
    : -1;

  if (currentStepIndex > 0) {
    for (let i = 0; i < currentStepIndex; i++) {
      const stepId = initProgress.getInitSteps()[i].id;
      if (!initProgress.getCompletedSteps().has(stepId)) {
        initProgress.completeStep(stepId);
      }
    }
  }

  if (currentMappedStep && initProgress.getActiveStep() !== currentMappedStep) {
    initProgress.setActiveStep(currentMappedStep);
  }
}

function awaitAsyncInitCompletion(
  module: BespokeSynthModule,
  ctx: InitSequenceContext,
  statePollInterval: number,
): Promise<void> {
  const { initProgress } = ctx;
  return new Promise<void>((resolve, reject) => {
    console.log('Waiting for async initialization...');

    const initTimeout = window.setTimeout(() => {
      clearInterval(statePollInterval);
      delete bespokeWindow.__bespoke_on_init_complete;

      const elapsed = ((performance.now() - initProgress.getInitStartTime()) / 1000).toFixed(1);
      console.error(`Initialization timed out after ${elapsed}s`);

      reject(new Error(`Initialization timed out after ${elapsed}s. Check console for details.`));
    }, ASYNC_INIT_TIMEOUT_MS);

    bespokeWindow.__bespoke_on_init_complete = (status: number) => {
      console.log('__bespoke_on_init_complete called with status:', status);

      window.clearTimeout(initTimeout);
      clearInterval(statePollInterval);
      delete bespokeWindow.__bespoke_on_init_complete;

      if (status === 0) {
        initProgress.completeAllSteps();
        resolve();
      } else {
        const errorMsg = getInitErrorMessage(module, status);
        reject(new Error(`Initialization failed: ${errorMsg} (code: ${status})`));
      }
    };
  });
}

function getInitErrorMessage(module: BespokeSynthModule, code: number): string {
  const cppError = module._bespoke_get_init_error();
  if (typeof cppError === 'number') {
    const detail = module.UTF8ToString(cppError);
    if (detail) return detail;
  }

  const messages: Record<number, string> = {
    [-1]: 'WebGPU initialization failed - browser may not support WebGPU',
    [-2]: 'Renderer initialization failed - shader compilation error',
    [-3]: 'Audio backend initialization failed',
    [-4]: 'Failed to start async WebGPU initialization',
    [-5]: 'WebGL2 initialization failed - see console for details',
  };
  return messages[code] || 'Unknown error';
}

export interface PostInitContext {
  module: BespokeSynthModule;
  canvasHost: CanvasHost;
  audio: AudioController;
  live: LiveInstrument;
  patches: PatchSessionController;
  scriptPanel: ScriptPanelHandle | null;
  notify: (message: string, durationMs?: number) => void;
}

/**
 * Everything that follows a successful init and depends on the URL: render-test scenes, `?patch=`,
 * the audio backend announcement, and which patch the page opens with - a share link, else the
 * work the last page left behind, else the opening patch.
 */
export function applyPostInitOptions(ctx: PostInitContext): void {
  const { module, canvasHost, audio, live, patches, scriptPanel } = ctx;

  scriptPanel?.attach(module);
  // QWERTY and MIDI-in notes carry their start time while the AudioWorklet engine plays.
  live.setAudioClock(() => audio.runningEngine()?.getContext() ?? null);
  if (live.enableClockIfRequested()) console.log('MIDI clock out enabled (?midiClock=1)');
  // Graph notes (sequencers, drums, arp...) follow the selected MIDI port, delayed by the queued audio.
  live.setGraphNoteLatency(() => audio.queuedAudioMs());
  live.startGraphNotes();

  const renderTestScene = getRenderTestScene();
  if (renderTestScene > 0) {
    module._bespoke_set_render_test_mode(renderTestScene);
    console.log(`Render test mode: scene ${renderTestScene} loaded (?renderTest=${renderTestScene})`);
  }

  const bundledPatch = BUNDLED_PATCHES[new URLSearchParams(window.location.search).get('patch') ?? ''];
  if (bundledPatch) {
    if (loadBundledLayout(module, bundledPatch)) module._bespoke_fit_on_open();
    else console.warn(`Bundled patch ${bundledPatch} could not be loaded`);
  }

  const activeBackend = module._bespoke_get_renderer_backend() === 1 ? 'webgl' : 'webgpu';
  canvasHost.rendererBackend = activeBackend;
  publishRendererBreadcrumbs(activeBackend, canvasHost.rendererFallbackReason);

  const debugSelect = document.getElementById('webglDebugSelect') as HTMLSelectElement | null;
  if (debugSelect) debugSelect.disabled = activeBackend !== 'webgl';

  const rendererSelect = document.getElementById('rendererSelect') as HTMLSelectElement | null;
  if (rendererSelect) rendererSelect.value = activeBackend;

  audio.announceBackend();

  if (isAudioWorkletPocRequested()) {
    // Debug-only probe: loaded on demand so the main bundle does not carry it.
    void import('../audio/workletPoc').then(({ runAudioWorkletPoc }) => runAudioWorkletPoc()).then((result) => {
      console.log('AudioWorklet POC result:', result);
      (window as unknown as Record<string, unknown>).__bespokeAudioWorkletPoc = result;
      module._bespoke_set_audio_backend_id(2);
    });
  }

  // The patch the page opened with is the session's clean starting point.
  patches.begin();
  patches.pauseBackground();
  void openStartingPatch(patches).finally(() => patches.resumeBackground());
}

/** A share link wins (it was asked for); otherwise the previous page's unsaved work comes back. */
async function openStartingPatch(patches: PatchSessionController): Promise<void> {
  try {
    const hadShareLink = await patches.loadShared(window.location.hash);
    if (hadShareLink) return;
    if (recoveryRequested(window.location.search, window.location.hash)) await patches.restoreRecovery();
  } catch (error) {
    console.error('Could not open the starting patch:', error);
  }
}
