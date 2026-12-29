import type { BespokeSynthApp } from './BespokeSynthApp';
import { wasmMalloc } from './wasmStrings';
import type { CaptureScreenshotOptions } from '../rendererMode';
import {
  downloadPatchState,
  getPatchStateJson,
  getPlaceholderCount,
  loadPatchStateJson,
  pickPatchFile,
} from '../patchState';
import {
  onScreenshotCaptured,
  downloadScreenshot,
  resolveRendererBackend,
  switchRendererPreference,
  type RendererBackend,
} from '../rendererMode';
import { getMpeInputZones } from '../midi';
import type { MpeSettings } from '../mpe/mpeSettings';
import { switchAudioPreference, type AudioBackendId } from '../audio/audioMode';
import { readEngineStats } from '../audio/engineStats';
import { readGpuPassTimings } from '../gpuProfile';
import { colorModeFromCode } from '../colorMode';
import { downloadOfflineWav, renderOfflineWav } from '../samples/offlineExport';
import { parsePatchFragment, writeShareUrl } from '../samples/patchShare';
import { importAudioFile } from '../samples/sampleIo';
import { getLastKeyCodes } from './inputBridge';
import { readNoteEditor } from './noteEditor';
import { readPerformance } from './performance';
import { readCString, readJson, withCStrings } from './wasmStrings';
import { loadTuningText, type TuningKind } from '../samples/tuningIo';
import { deleteTake, listTakes, readTakeFile } from '../recording/takeStore';
import { loadTakeIntoSampler, takeDropTarget } from '../recording/takeSampler';
import { readArmedStems } from '../recording/takeRecorder';

interface ControlRect {
  x: number;
  y: number;
  width: number;
  height: number;
}

/** The `window.__bespoke` surface (console, Playwright). Its type is BespokePublicApi. */
export function createPublicApi(app: BespokeSynthApp) {
  return {
    createModule: (type: string, x: number, y: number): number => {
      const mod = app.getModule();
      if (mod?.ccall) {
        return Number(mod.ccall('bespoke_create_module', 'number', ['string', 'number', 'number'], [type, x, y]));
      }
      return -1;
    },
    deleteModule: (id: number) => app.getModule()?._bespoke_delete_module(id),
    connectModules: (srcId: number, destId: number) =>
      app.getModule()?._bespoke_connect_modules(srcId, destId),
    /** `time`: AudioContext seconds to start at (AudioWorklet engine only), 0 = at once. */
    midiNoteOn: (channel: number, pitch: number, velocity: number, time = 0) =>
      app.getModule()?._bespoke_midi_note_on(channel, pitch, velocity, time),
    midiNoteOff: (channel: number, pitch: number, time = 0) =>
      app.getModule()?._bespoke_midi_note_off(channel, pitch, time),
    midiCc: (channel: number, cc: number, value: number) =>
      app.getModule()?._bespoke_midi_cc(channel, cc, value),
    getModuleCount: () => app.getModule()?._bespoke_get_module_count() ?? 0,
    setThemeColor: (colorId: number, r: number, g: number, b: number, a = 1.0) =>
      app.getModule()?._bespoke_set_theme_color(colorId, r, g, b, a),
    resetTheme: () => app.getModule()?._bespoke_reset_theme(),
    /** Theme preset: 0 Dark, 1 Classic Bespoke, 2 High contrast. */
    setTheme: (preset: number) => app.getModule()?._bespoke_set_theme(preset),
    getTheme: () => app.getModule()?._bespoke_get_theme() ?? 0,
    /** Live cables: 0 Off, 1 Subtle, 2 Full (what is shown; reduced motion shows 0). */
    setCableActivity: (activity: number) => app.getModule()?._bespoke_set_cable_activity(activity),
    getCableActivity: () => app.getModule()?._bespoke_get_cable_activity() ?? 0,
    /** How the last frame drew the cables from output `port` of a module. */
    getCableSignal: (moduleId: number, port = 0): 'plain' | 'silent' | 'active' => {
      const drawn = app.getModule()?._bespoke_get_cable_signal(moduleId, port) ?? 0;
      return drawn === 2 ? 'active' : drawn === 1 ? 'silent' : 'plain';
    },
    /** The outputs the canvas asks the engine to watch: the ones with a cable on screen while playing. */
    getSignalWatchGeneration: () => app.getModule()?._bespoke_signal_watch_generation() ?? 0,
    captureScreenshot: async (options?: CaptureScreenshotOptions) => app.captureScreenshot(options ?? {}),
    downloadScreenshot,
    onScreenshotCaptured,
    getStateJson: () => getPatchStateJson(app.getModule()),
    loadStateJson: (json: string) => {
      const loaded = loadPatchStateJson(app.getModule(), json);
      // The session follows the module, so a later save or auto-save cannot write to the previous patch.
      if (loaded) app.patches.adoptLoaded({ origin: 'api' });
      return loaded;
    },
    /** Modules in the loaded patch that this build only holds as placeholders. */
    getPlaceholderCount: () => getPlaceholderCount(app.getModule()),
    /** Tooltip for what the pointer rests on ("" for none); the canvas draws it after a short dwell. */
    getHoverHelp: () => {
      const mod = app.getModule();
      return mod ? readCString(mod, mod._bespoke_get_hover_help()) : '';
    },
    /** Help language as a BCP 47 tag (the app passes navigator.language at startup). */
    setHelpLocale: (tag: string) => {
      const mod = app.getModule();
      if (mod) withCStrings(mod, [tag], (ptr) => mod._bespoke_set_help_locale(ptr));
    },
    downloadPatch: (filename?: string) => {
      downloadPatchState(app.getModule(), filename);
      app.patches.noteExported();
    },
    loadPatchFile: async () => {
      const file = await pickPatchFile();
      return file ? app.patches.loadFile(file) : false;
    },
    loadBundledLayout: (path: string) => app.patches.loadBundled(path, path.split('/').pop() ?? path),
    /** The working patch: its saved id and name, where it came from, and whether it has unsaved changes. */
    getPatchSession: () => ({
      ...app.patches.refreshState(),
      recoverySavedAt: app.patches.getRecoverySavedAt(),
    }),
    /** Writes the recovery snapshot now (otherwise it follows edits within a couple of seconds). */
    flushRecovery: () => app.patches.flush(),
    discardRecovery: () => app.patches.discardRecovery(),
    savePatch: async (name?: string) => (await app.patches.save(name))?.id ?? null,
    saveAsPatch: async (name: string) => (await app.patches.saveAs(name))?.id ?? null,
    newPatch: () => app.patches.newPatch(),
    getAudioHealth: () => app.getAudioHealth(),
    /**
     * What the browser reports about the output: AudioContext state, whether its clock advances,
     * output devices listed, and a verdict ({ level, state, message }). See src/audio/audioStatus.ts.
     */
    getAudioStatus: () => app.getAudioStatus(),
    /** Plan compiles, publishes and control fast-path counters (a knob drag publishes nothing). */
    getEngineStats: () => readEngineStats(app.getModule()),
    getAudioBackend: () => app.getAudioBackendChoice().backend,
    getAudioBackendChoice: () => app.getAudioBackendChoice(),
    getAudioRingStats: () => app.getAudioRingStats(),
    setAudioBackend: (backend: AudioBackendId) => switchAudioPreference(backend),
    play: () => app.play(),
    stop: () => app.stop(),
    runAudioWorkletPoc: (opts?: { stallMs?: number; settleMs?: number }) =>
      import('../audio/workletPoc').then(({ runAudioWorkletPoc }) => runAudioWorkletPoc(opts)),
    /** 'sdf' or 'pixel' (?debugFont=pixel, or the SDF atlas failed to load). */
    getFontMode: () => (app.getModule()?._bespoke_get_font_mode() === 1 ? 'pixel' : 'sdf'),
    /** Live analyzer FFT counters: CPU (render thread) vs WebGPU compute dispatches. */
    getAnalyzerStats: () => {
      const mod = app.getModule();
      return {
        cpuFftCount: mod?._bespoke_get_analyzer_cpu_fft_count() ?? 0,
        gpuFftCount: mod?._bespoke_get_analyzer_gpu_fft_count() ?? 0,
      };
    },
    /** Uncaptured WebGPU errors on the current context (zero for WebGL2). */
    getGpuHealth: () => ({
      uncapturedErrorCount: app.getModule()?._bespoke_get_gpu_uncaptured_error_count() ?? 0,
    }),
    /**
     * GPU time of the main 2D render pass and the analyzer FFT compute pass (WebGPU timestamp
     * queries). `state` is 'off' unless the page was opened with ?gpuProfile=1.
     */
    getGpuPassTimings: () => readGpuPassTimings(app.getModule()),
    setRendererBackend: (backend: RendererBackend) => switchRendererPreference(backend),
    getRendererBackend: () => {
      const mod = app.getModule();
      if (mod) {
        return mod._bespoke_get_renderer_backend() === 1 ? 'webgl' : 'webgpu';
      }
      return resolveRendererBackend();
    },
    /** true/1 = canonical scene, 2 = drum bus scene, false/0 = off. */
    setRenderTestMode: (scene: boolean | number) =>
      app.getModule()?._bespoke_set_render_test_mode(typeof scene === 'number' ? scene : scene ? 1 : 0),
    getRenderTestMode: () => (app.getModule()?._bespoke_get_render_test_mode() ?? 0) > 0,
    getRenderTestScene: () => app.getModule()?._bespoke_get_render_test_mode() ?? 0,
    setWebGLDebugMode: (mode: number) => app.getModule()?._bespoke_set_webgl_debug_mode(mode),
    setFontTestVisible: (visible: boolean) => {
      const mod = app.getModule();
      mod?._bespoke_set_font_test_visible(visible ? 1 : 0);
      mod?._bespoke_render();
    },
    /** Layout size in CSS pixels, exact backing size, and backing pixels per CSS pixel. */
    getCanvasSize: () => app.getCanvasSize(),
    /** What the WebGPU canvas is presented as (?color=); always 'srgb' on WebGL2. */
    getColorMode: () => colorModeFromCode(app.getModule()?._bespoke_get_color_mode() ?? 0),
    renderFrame: () => app.getModule()?._bespoke_render(),
    /** Frames drawn since the counters were reset; an idle patch draws none (render_if_needed). */
    getHostRenderCount: () => app.getModule()?._bespoke_get_host_render_count() ?? 0,
    /** Animation frames `bespoke_render_if_needed` declined since the counters were reset. */
    getHostRenderSkipCount: () => app.getModule()?._bespoke_get_host_render_skip_count() ?? 0,
    /** Drawn-frame timing and counts, for the performance spec and the console. */
    getRenderStats: () => ({
      ...app.getFrameTimeStats(),
      hostFrames: app.getHostFrameCount(),
      drawnFrames: app.getHostDrawnFrameCount(),
      renderCalls: app.getModule()?._bespoke_get_host_render_count() ?? 0,
      skippedCalls: app.getModule()?._bespoke_get_host_render_skip_count() ?? 0,
      needsRedraw: (app.getModule()?._bespoke_needs_redraw() ?? 0) === 1,
      /** Shader pipelines still compiling; what they draw is missing until this is 0. */
      pendingPipelines: app.getModule()?._bespoke_get_pending_pipeline_count() ?? 0,
      compatibilityAdapter: (app.getModule()?._bespoke_uses_compatibility_adapter() ?? 0) === 1,
      gpuPowerPreference: (app.getModule()?._bespoke_get_gpu_power_preference() ?? 0) === 1 ? 'high' : 'low',
    }),
    /** Advances on every change the saved patch could show; equal values mean no edit happened. */
    getEditGeneration: () => app.getModule()?._bespoke_get_edit_generation() ?? 0,
    requestRedraw: () => app.requestRedraw(),

    getHostMouseDownCount: () => app.getModule()?._bespoke_get_host_mouse_down_count() ?? 0,
    resetHostCounters: () => app.getModule()?._bespoke_reset_host_counters(),
    getHostFrameCount: () => app.getHostFrameCount(),
    getLastKeyCodes,
    // --- Live instrument: undo, MIDI learn/out, QWERTY, tuning, scripts, touch ---
    undo: () => (app.getModule()?._bespoke_undo() ?? 0) === 1,
    redo: () => (app.getModule()?._bespoke_redo() ?? 0) === 1,
    getUndoDepth: () => app.getModule()?._bespoke_get_undo_depth() ?? 0,
    getRedoDepth: () => app.getModule()?._bespoke_get_redo_depth() ?? 0,
    setControlValue: (moduleId: number, name: string, value: number) => {
      const mod = app.getModule();
      if (!mod) return;
      withCStrings(mod, [name], (ptr) => mod._bespoke_set_control_value(moduleId, ptr, value));
    },
    getControlValue: (moduleId: number, name: string) => {
      const mod = app.getModule();
      if (!mod) return NaN;
      return withCStrings(mod, [name], (ptr) => mod._bespoke_get_control_value(moduleId, ptr));
    },
    getModuleInfo: (moduleId: number) => {
      const mod = app.getModule();
      return mod ? readJson<Record<string, number | string>>(mod, mod._bespoke_get_module_info_json(moduleId), {}) : {};
    },
    /** A `noteclip` module's notes as the patch saves them: {"length":beats,"notes":[[start,length,pitch,velocity],...]}. */
    getNoteClip: (moduleId: number) => {
      const mod = app.getModule();
      if (!mod) return '';
      return withCStrings(mod, ['clip'], (ptr) => readCString(mod, mod._bespoke_get_module_string(moduleId, ptr)));
    },
    /** Replaces the clip (one undo step) without interrupting what plays; false for text that is no clip. */
    setNoteClip: (moduleId: number, clip: string) => {
      const mod = app.getModule();
      if (!mod) return false;
      return withCStrings(mod, ['clip', clip], (key, text) => mod._bespoke_set_module_string(moduleId, key, text)) === 1;
    },
    /** Opens the piano roll on a `noteclip` module; without one, closes it. */
    openNoteEditor: (moduleId = -1) => app.getModule()?._bespoke_open_note_editor(moduleId) === 1,
    /** The piano roll's view, selection, cursor and where its parts are on the canvas. */
    getNoteEditor: () => {
      const mod = app.getModule();
      return mod ? readNoteEditor(mod) : { open: false as const };
    },
    /**
     * Imports a MIDI file (its bytes) as File > Import MIDI does, asking about the tempo when it
     * differs. Resolves to the number of clips added.
     */
    importMidi: (bytes: ArrayLike<number>, name = 'import.mid') =>
      app.importMidi(new File([Uint8Array.from(bytes)], name)),
    /** A control's box in CSS pixels relative to the canvas; null when the module shows none. */
    getControlRect: (moduleId: number, name: string) => {
      const mod = app.getModule();
      if (!mod) return null;
      const rect = withCStrings(mod, [name], (ptr) =>
        readJson<Partial<ControlRect>>(mod, mod._bespoke_get_control_rect_json(moduleId, ptr), {}),
      );
      return rect.width === undefined ? null : (rect as ControlRect);
    },
    /** The pinned controls and every snapshots module's slots, with what plays. */
    getPerformance: () => {
      const mod = app.getModule();
      return mod ? readPerformance(mod) : { pins: [], scenes: [] };
    },
    /** Slots count from 0. Returns how many controls were stored, -1 for a bad module or slot. */
    captureScene: (moduleId: number, slot: number) => app.getModule()?._bespoke_scene_capture(moduleId, slot) ?? -1,
    recallScene: (moduleId: number, slot: number) => (app.getModule()?._bespoke_scene_recall(moduleId, slot) ?? 0) === 1,
    setPinned: (moduleId: number, control: string, pinned: boolean) => {
      const mod = app.getModule();
      if (!mod) return false;
      return withCStrings(mod, [control], (ptr) => mod._bespoke_set_pinned(moduleId, ptr, pinned ? 1 : 0)) === 1;
    },
    getModules: () => {
      const mod = app.getModule();
      return mod ? readJson<Array<{ id: number; type: string }>>(mod, mod._bespoke_get_modules_json(), []) : [];
    },
    midiLearn: (moduleId: number, control = '') => {
      const mod = app.getModule();
      if (!mod) return false;
      return withCStrings(mod, [control], (ptr) => mod._bespoke_midi_learn_arm(moduleId, ptr)) === 1;
    },
    cancelMidiLearn: () => app.getModule()?._bespoke_midi_learn_cancel(),
    getMidiLearnTarget: () => {
      const mod = app.getModule();
      if (!mod) return null;
      const moduleId = mod._bespoke_midi_learn_get_module();
      return moduleId >= 0 ? { moduleId, control: readCString(mod, mod._bespoke_midi_learn_get_control()) } : null;
    },
    getMidiCcMap: () => {
      const mod = app.getModule();
      return mod ? readJson<unknown[]>(mod, mod._bespoke_get_midi_cc_map_json(), []) : [];
    },
    setMidiNoteChannel: (channel: number) => app.getModule()?._bespoke_set_midi_note_channel(channel),
    getMidiNoteChannel: () => app.getModule()?._bespoke_get_midi_note_channel() ?? -1,
    listMidiOutputs: () => app.live.midiOut.listOutputs(),
    selectMidiOutput: (id: string | null) => app.live.midiOut.selectOutput(id),
    getMidiOutLog: () => app.live.midiOut.getLog(),
    clearMidiOutLog: () => app.live.midiOut.clearLog(),
    getMpeSettings: () => app.live.getMpeSettings(),
    setMpeSettings: (change: Partial<MpeSettings>) => app.live.setMpeSettings(change),
    getMpeInputZones: () => getMpeInputZones(),
    setQwertyPiano: (enabled: boolean) => app.live.piano.setEnabled(enabled),
    getQwertyPiano: () => app.live.piano.getState(),
    loadTuning: (kind: TuningKind, text: string, name = '') => {
      const mod = app.getModule();
      return mod ? loadTuningText(mod, kind, text, name) : { ok: false, error: 'not ready' };
    },
    getNoteFrequency: (pitch: number) => app.getModule()?._bespoke_get_note_frequency(pitch) ?? 0,
    runScript: (code?: string, moduleId?: number) => app.getScriptPanel()?.run(code, moduleId) ?? -1,
    stopScript: () => app.getScriptPanel()?.stop(),
    getScriptStatus: () => app.getScriptPanel()?.status() ?? 'unavailable',
    getScriptLog: () => app.getScriptPanel()?.log() ?? [],
    getSampleRate: () => app.getModule()?._bespoke_get_sample_rate() ?? 44100,
    isSpawnMenuOpen: () => (app.getModule()?._bespoke_is_text_entry_active() ?? 0) === 1,
    getTransportBeat: () => {
      app.syncAudioEngine();
      return app.getModule()?._bespoke_get_transport_beat() ?? 0;
    },
    /** Latest output samples (analyzer ring), for pitch/level checks. */
    getOutputWaveform: (count = 2048) => {
      const mod = app.getModule();
      if (!mod) return [];
      app.syncAudioEngine();
      const ptr = wasmMalloc(mod, count * 4);
      try {
        const copied = mod._bespoke_copy_output_waveform(ptr, count);
        return Array.from(mod.HEAPF32.subarray(ptr >> 2, (ptr >> 2) + copied));
      } finally {
        mod._free(ptr);
      }
    },
    importSampleFile: (file: File) => {
      const mod = app.getModule();
      return mod ? importAudioFile(mod, file) : Promise.resolve(-1);
    },
    renderOfflineWav: (options?: { seconds?: number; sampleRate?: number; bitsPerSample?: 16 | 24 | 32 }) => {
      const mod = app.getModule();
      return mod ? renderOfflineWav(mod, options) : null;
    },
    downloadOfflineWav: (options?: { seconds?: number; sampleRate?: number }) => {
      const mod = app.getModule();
      return mod ? downloadOfflineWav(mod, options) : false;
    },
    sharePatch: async () => {
      const json = getPatchStateJson(app.getModule());
      return writeShareUrl(json);
    },
    // ---- recording (src/recording/, docs/wasm/samples.md#recording) ----
    /** Rec: starts Play and a take; resolves true once frames reach the writer. */
    startRecording: () => app.recorder.start(),
    /** Ends the take; resolves with its take.json (null if nothing was saved). */
    stopRecording: () => app.recorder.stop(),
    getRecordingState: () => ({
      state: app.recorder.state,
      seconds: app.recorder.elapsedSeconds(),
      takeId: app.recorder.activeTakeId(),
      error: app.recorder.lastErrorMessage(),
    }),
    listTakes: () => listTakes(app.recorder.activeTakeId()),
    /** One file of a take (master.wav, stem-*.wav, take.mid) as bytes, or null. */
    readTakeFile: async (takeId: string, file: string) => {
      const blob = await readTakeFile(takeId, file);
      return blob ? blob.arrayBuffer() : null;
    },
    deleteTake: (takeId: string) => deleteTake(takeId),
    /** Loads a take's WAV into a Sampler; with (x, y) in canvas CSS pixels, as a drop there would. */
    loadTakeIntoSampler: async (takeId: string, file: string, x?: number, y?: number) => {
      const mod = app.getModule();
      if (!mod) return null;
      const target = x !== undefined && y !== undefined ? takeDropTarget(mod, x, y) : null;
      return loadTakeIntoSampler(mod, takeId, file, `${takeId} ${file}`, target);
    },
    setStemArmed: (moduleId: number, armed: boolean) =>
      (app.getModule()?._bespoke_set_module_stem_armed(moduleId, armed ? 1 : 0) ?? 0) === 1,
    getStemArmed: () => {
      const mod = app.getModule();
      return mod ? readArmedStems(mod) : [];
    },
    loadSharedPatch: async (hash?: string) => {
      const decoded = await parsePatchFragment(hash ?? window.location.hash);
      if (decoded.status !== 'ok') return false;
      return (await app.patches.loadJson(decoded.json, { origin: 'share', name: 'Shared patch' })).ok;
    },
  };
}

export type BespokePublicApi = ReturnType<typeof createPublicApi>;

declare global {
  interface Window {
    __bespoke?: BespokePublicApi;
  }
}

export function installPublicApi(app: BespokeSynthApp): void {
  window.__bespoke = createPublicApi(app);
}
