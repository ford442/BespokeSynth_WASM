/**
 * BespokeSynth WASM TypeScript Definitions
 * Provides type-safe access to the WASM module from JavaScript/TypeScript
 * 
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

/// <reference types="emscripten" />

/**
 * BespokeSynth WASM Module interface
 */
export interface BespokeSynthModule extends EmscriptenRuntime {
    // Initialization
    _bespoke_init(width: number, height: number, sampleRate: number, bufferSize: number): number;
    _bespoke_shutdown(): void;

    // Audio processing
    _bespoke_process_audio(): void;
    _bespoke_process_audio_block(output: number, frames: number): void;
    _bespoke_set_sample_rate(sampleRate: number): void;
    _bespoke_set_buffer_size(bufferSize: number): void;
    _bespoke_get_sample_rate(): number;
    _bespoke_get_buffer_size(): number;

    // Rendering
    _bespoke_set_frame_delta(deltaSeconds: number): void;
    _bespoke_render(): void;
    /** Draws only when something changed or live content is due; 1 when a frame was drawn. */
    _bespoke_render_if_needed(): number;
    /** 1 when `_bespoke_render_if_needed` would draw now. */
    _bespoke_needs_redraw(): number;
    _bespoke_request_redraw(): void;
    _bespoke_set_live_redraw_hz(hz: number): void;
    _bespoke_get_host_render_skip_count(): number;
    /** Advances on every change the saved patch could contain; equal values mean no change. */
    _bespoke_get_edit_generation(): number;
    _bespoke_set_gpu_power_preference(preference: number): void;
    _bespoke_get_gpu_power_preference(): number;
    /** Canvas colour space on WebGPU: 0 sRGB, 1 display-p3, 2 display-p3 HDR. Call before bespoke_init. */
    _bespoke_set_color_mode(mode: number): void;
    _bespoke_get_color_mode(): number;
    /** Shader pipelines still compiling; init completes with the basic ones. */
    _bespoke_get_pending_pipeline_count(): number;
    /** 1 when a WebGPU compatibility adapter draws because there is no core one. */
    _bespoke_uses_compatibility_adapter(): number;
    /** ?gpuProfile=1: request timestamp-query at the next WebGPU init. */
    _bespoke_set_gpu_profiling(enabled: number): void;
    /** 0 off, 1 asked for but unavailable, 2 timing passes. */
    _bespoke_get_gpu_profiling_state(): number;
    /** pass: 0 main 2D, 1 analyzer FFT; field: 0 last ms, 1 avg ms, 2 max ms, 3 samples. */
    _bespoke_get_gpu_pass_timing(pass: number, field: number): number;
    /** Layout size in CSS pixels, exact backing store, backing pixels per CSS pixel. Also before bespoke_init. */
    _bespoke_resize(width: number, height: number, pixelWidth: number, pixelHeight: number, pixelRatio: number): void;
    /** Largest canvas side the GPU can draw to; 0 until known. */
    _bespoke_get_max_canvas_size(): number;
    _bespoke_reset_host_counters(): void;
    _bespoke_get_host_render_count(): number;
    _bespoke_get_host_mouse_down_count(): number;
    _bespoke_get_gpu_uncaptured_error_count(): number;

    // Input handling
    _bespoke_mouse_move(x: number, y: number): void;
    _bespoke_mouse_down(x: number, y: number, button: number): void;
    _bespoke_mouse_up(x: number, y: number, button: number): void;
    _bespoke_mouse_wheel(deltaX: number, deltaY: number): void;
    _bespoke_key_down(keyCode: number, modifiers: number): void;
    _bespoke_key_up(keyCode: number, modifiers: number): void;

    // Module management
    _bespoke_create_module(type: number, x: number, y: number): number;
    _bespoke_delete_module(moduleId: number): void;
    _bespoke_connect_modules(sourceId: number, destId: number): void;

    // Control access
    _bespoke_set_control_value(moduleId: number, controlName: number, value: number): void;
    _bespoke_get_control_value(moduleId: number, controlName: number): number;
    /** `time`: AudioContext seconds to start at (AudioWorklet engine), 0 = at once. */
    _bespoke_midi_note_on(channel: number, pitch: number, velocity: number, time: number): void;
    _bespoke_midi_note_off(channel: number, pitch: number, time: number): void;
    _bespoke_midi_cc(channel: number, cc: number, value: number): void;
    /**
     * A note with its own expression. `noteId` (nextNoteId in src/mpe/noteExpression.ts) is new per
     * note-on and addresses it below; bend in semitones, pressure and slide 0..1. Not subject to
     * the listen channel.
     */
    _bespoke_expressive_note_on(
      noteId: number,
      channel: number,
      pitch: number,
      velocity: number,
      bend: number,
      pressure: number,
      slide: number,
      time: number,
    ): void;
    _bespoke_expressive_note_off(noteId: number, channel: number, pitch: number, time: number): void;
    _bespoke_note_expression(noteId: number, bend: number, pressure: number, slide: number, time: number): void;

    // State management
    _bespoke_save_state(filename: number): number;
    _bespoke_load_state(filename: number): number;
    _bespoke_get_state_json(): number;
    _bespoke_load_state_json(json: number): number;
    _bespoke_load_layout(path: number): number;

    // Transport
    _bespoke_play(): void;
    _bespoke_stop(): void;
    _bespoke_set_tempo(bpm: number): void;
    _bespoke_get_tempo(): number;

    // Debug/info
    _bespoke_get_version(): number;
    _bespoke_get_cpu_load(): number;
    _bespoke_get_module_count(): number;

    // Audio backend / health
    _bespoke_set_external_audio(enabled: number): void;
    _bespoke_get_external_audio(): number;
    _bespoke_set_external_sample_rate(sampleRate: number): void;
    _bespoke_set_audio_backend_id(backend: number): void;
    /** Opens the SDL2 output (last-resort backend, nothing opens it at load). 1 = open, 0 = failed. */
    _bespoke_enable_sdl_audio(): number;
    _bespoke_is_sdl_audio_open(): number;
    _bespoke_get_audio_health_json(): number;
    /** JSON EngineStats (src/audio/engineStats.ts); valid until the next call. */
    _bespoke_get_engine_stats_json(): number;
    _bespoke_reset_audio_health(): void;
    _bespoke_set_audio_queue_stats(depthFrames: number, capacityFrames: number, externalUnderruns: number): void;

    // AudioWorklet engine (Option A): a second, DSP-only instance plays the graph
    /** 1: the worklet engine plays; notes and graph changes go to `bespokeAudioRemote`. */
    _bespoke_set_audio_remote(enabled: number): void;
    _bespoke_get_audio_remote(): number;
    /** Must equal the audio module's _bespoke_audio_wire_abi. */
    _bespoke_get_audio_wire_abi(): number;
    /** Encodes the latest graph; writes the byte length to the int at `outLength`. */
    _bespoke_encode_audio_graph(outLength: number): number;
    /** The graph as the canvas holds it now, for the export Worker. */
    _bespoke_encode_offline_graph(outLength: number): number;
    /** Encodes the clip `moduleId` plays (0 when it plays none); the byte length goes to `outLength`. */
    _bespoke_encode_note_clip(moduleId: number, outLength: number): number;
    /** out[0] channels, out[1] frames, out[2]/out[3] plane pointers; 0 when the looper holds nothing here. */
    _bespoke_get_looper_info(moduleId: number, out: number): number;
    _bespoke_get_sample_count(): number;
    /** Writes [channels, frames, sampleRate, planarPtr] into 4 ints at `out`; 0 when absent. */
    _bespoke_get_sample_info(id: number, out: number): number;
    /** Generation of sample `id`'s resident buffer; 0 once it was evicted. */
    _bespoke_get_sample_generation(id: number): number;
    /** JSON string[] of sample hashes a snapshot wanted but that are not resident; clears the list. */
    _bespoke_take_missing_samples(): number;
    /** After loading missing samples: rebuild the graph so samplers bind to them. */
    _bespoke_samples_restored(): void;
    /** Resident sample + looper memory budget; unused buffers past it are evicted. */
    _bespoke_set_resource_budget_mb(megabytes: number): void;
    _bespoke_set_remote_audio_status(beat: number, peakL: number, peakR: number, inputPeak: number): void;
    /** Remote mode: where to copy the worklet engine's module taps, and their size. */
    _bespoke_tap_mirror_ptr(): number;
    _bespoke_tap_bus_bytes(): number;
    /** Live cables: 0 Off, 1 Subtle, 2 Full. Reduced motion shows Off whatever is set. */
    _bespoke_set_cable_activity(activity: number): void;
    _bespoke_get_cable_activity(): number;
    /** Changes when the outputs the canvas wants watched do; then read them with _bespoke_signal_watches. */
    _bespoke_signal_watch_generation(): number;
    /** Writes up to `maxWatches` (moduleId, port) int pairs to `out`; returns the number of watches. */
    _bespoke_signal_watches(out: number, maxWatches: number): number;
    /** Remote mode: where to copy the worklet engine's signal taps, and the most bytes they take. */
    _bespoke_signal_mirror_ptr(): number;
    _bespoke_signal_bus_bytes(): number;
    /** How the last frame drew the cables from an output: 0 plain, 1 silent, 2 active. */
    _bespoke_get_cable_signal(sourceModuleId: number, sourcePort: number): number;
    _bespoke_push_analysis_samples(samples: number, count: number): void;
    /** Installed by the host while the worklet engine is live (src/audio/workletEngineBackend.ts). */
    bespokeAudioRemote?: BespokeAudioRemoteHooks;
    /**
     * Installed when SDL2 opens; returns its AudioContext without relying on Closure's
     * internal property names.
     */
    bespokeGetSdlAudioContext?: () => AudioContext | null;

    // WebGPU event pump
    _bespoke_process_events(): void;

    // Initialization state
    _bespoke_get_init_state(): number;
    _bespoke_get_init_error(): number;
    _bespoke_is_fully_initialized(): number;

    // Theming
    _bespoke_set_theme_color(colorId: number, r: number, g: number, b: number, a: number): void;
    _bespoke_reset_theme(): void;
    /** Theme preset: 0 Dark, 1 Classic Bespoke, 2 High contrast. */
    _bespoke_set_theme(preset: number): void;
    _bespoke_get_theme(): number;

    // Renderer backend selection
    _bespoke_set_renderer_backend(backend: number): void;
    _bespoke_get_renderer_backend(): number;
    /** 0 = SDF atlas (default), 1 = 5x7 pixel font. Call before bespoke_init. */
    _bespoke_set_font_mode(mode: number): void;
    /** 1 when text uses the pixel font (requested, or the SDF atlas failed to load). */
    _bespoke_get_font_mode(): number;
    _bespoke_is_webgl2_supported(): number;
    _bespoke_get_webgl2_error(): number;
    _bespoke_set_webgl_preserve_drawing_buffer(enabled: number): void;
    _bespoke_set_webgl_debug_mode(mode: number): void;
    _bespoke_get_webgl_debug_mode(): number;

    /**
     * After a lost GPU device / WebGL context, with #canvas already replaced: rebuilds only the
     * renderer. WebGL2 (1): 0 on success, -5 when the new context or shaders fail. WebGPU (0): 1 when
     * started, and `window.__bespoke_on_init_complete` gets the outcome (0 on success) while the host
     * pumps `_bespoke_process_events`; -4 when WebGPU is not there.
     */
    _bespoke_reinit_renderer(backend: number): number;

    // Render-test capture (screenshots read the canvas itself, see src/rendererMode.ts)
    /** 0 off, 1 canonical synth voice, 2 drum bus. */
    _bespoke_set_render_test_mode(scene: number): void;
    /** Active render-test scene id (0 when off). */
    _bespoke_get_render_test_mode(): number;
    _bespoke_set_font_test_visible(visible: number): void;
    _bespoke_get_font_test_visible(): number;

    _bespoke_load_sample(bytes: number, len: number, name: number): number;
    _bespoke_get_sample_hash(sampleId: number): number;
    _bespoke_get_sample_name(sampleId: number): number;
    _bespoke_assign_sample(moduleId: number, hash: number): number;
    _bespoke_find_first_module(type: number): number;
    _bespoke_set_module_string(moduleId: number, key: number, value: number): number;
    _bespoke_get_module_string(moduleId: number, key: number): number;
    /** BCP 47 tag pointer (`navigator.language`); help falls back to English. */
    _bespoke_set_help_locale(tag: number): void;
    /** Pointer to the hover tooltip text ("" for none). */
    _bespoke_get_hover_help(): number;
    /** Desktop .bsk bytes (heap pointer + length); 0 on success. */
    _bespoke_import_desktop_savestate(bytes: number, length: number): number;
    /** Pointer to a /resource/ file's text ("" when missing), valid until the next call. */
    _bespoke_read_resource_text(path: number): number;
    _bespoke_push_input_audio(frames: number, framesCount: number): void;
    _bespoke_set_input_capture_active(active: number): void;
    _bespoke_set_offline_format(bitsPerSample: number): void;
    _bespoke_render_offline(seconds: number, sampleRate: number): number;
    _bespoke_get_offline_wav(outByteLength: number): number;
    _bespoke_get_offline_wav_size(): number;
    _bespoke_free_offline_render(): void;

    // Pointer input (mouse/touch/pen). modifiers: 1 shift, 2 alt, 4 ctrl, 8 meta.
    _bespoke_pointer_down(pointerId: number, x: number, y: number, button: number, modifiers: number): void;
    _bespoke_pointer_move(pointerId: number, x: number, y: number): void;
    _bespoke_pointer_up(pointerId: number, x: number, y: number, button: number): void;
    _bespoke_pointer_cancel(pointerId: number): void;
    _bespoke_long_press(x: number, y: number): void;
    _bespoke_canvas_zoom(factor: number, centerX: number, centerY: number): void;
    _bespoke_canvas_pan(dx: number, dy: number): void;
    /** 1 while a canvas text field (spawn / find search, rename, comment) has the keyboard. */
    _bespoke_is_text_entry_active(): number;
    /** Typed text (a UTF-8 C string) for the active canvas text field. */
    _bespoke_text_input(utf8: number): void;
    _bespoke_get_selection_count(): number;
    /** The canvas selection as patch JSON (C string, "" when nothing copyable is selected). */
    _bespoke_copy_selection_json(): number;
    /** Pastes patch JSON (C string) centred on a canvas point as one undo step; returns modules added. */
    _bespoke_paste_json(json: number, x: number, y: number): number;
    /**
     * Adds the `noteclip` modules of a patch JSON (C string, from src/clips/midiReader.ts) centred on a
     * canvas point and sets the tempo when `bpm` is above 0, as one undo step; returns clips added.
     */
    _bespoke_import_note_clips(json: number, x: number, y: number, bpm: number): number;
    /** Opens the piano roll on a note clip module (1 when it did); -1 closes it. */
    _bespoke_open_note_editor(moduleId: number): number;
    /** 1 while keys, copy, paste and delete are the piano roll's. */
    _bespoke_note_editor_has_focus(): number;
    /** 1 when a canvas point is on the open piano roll. */
    _bespoke_note_editor_contains(x: number, y: number): number;
    /** Wheel at a canvas point; 1 when the piano roll is there and used it. */
    _bespoke_note_editor_wheel(deltaX: number, deltaY: number, x: number, y: number, modifiers: number): number;
    /** Zooms the piano roll's axes about a point and scrolls it (two fingers). */
    _bespoke_note_editor_pinch(factorX: number, factorY: number, x: number, y: number, dx: number, dy: number): void;
    /** The piano roll's state as JSON (src/app/noteEditor.ts). */
    _bespoke_get_note_editor_json(): number;
    /** A clicked note on the clip's own Note cables; 0 when they cannot sound now. */
    _bespoke_preview_note(moduleId: number, pitch: number, velocity: number, isNoteOn: number): number;
    _bespoke_delete_selection(): void;
    _bespoke_zoom_to_fit(): void;
    /** Zooms to fit a patch just opened, never past 100 %. */
    _bespoke_fit_on_open(): void;
    /** JSON {id,type,x,y,width,height,screenX,screenY,scale}; "{}" when missing. */
    _bespoke_get_module_info_json(moduleId: number): number;
    _bespoke_get_control_rect_json(moduleId: number, controlName: number): number;
    /** JSON [{id,type}] */
    _bespoke_get_modules_json(): number;
    /** Modules with their controls as ParamDescriptors describe them (src/app/outline.ts). */
    _bespoke_get_outline_json(): number;
    _bespoke_set_reduced_motion(enabled: number): void;

    // Snapshots and the performance view (src/app/performance.ts)
    /** JSON {pins:[{module,control,wide}],scenes:[{id,active,pending,progress,leftOut,slots}]}. */
    _bespoke_get_performance_json(): number;
    /** Stores the controls in a slot (from 0); returns how many, -1 for a bad module or slot. */
    _bespoke_scene_capture(moduleId: number, slot: number): number;
    _bespoke_scene_recall(moduleId: number, slot: number): number;
    _bespoke_scene_clear(moduleId: number, slot: number): number;
    _bespoke_scene_copy(moduleId: number, from: number, to: number): number;
    _bespoke_scene_set_name(moduleId: number, slot: number, name: number): number;
    _bespoke_scene_set_color(moduleId: number, slot: number, color: number): number;
    _bespoke_set_pinned(moduleId: number, controlName: number, pinned: number): number;
    _bespoke_move_pin(from: number, to: number): number;
    _bespoke_set_pin_wide(index: number, wide: number): number;
    /** 1: the canvas ignores the pointer, the wheel and every key but Space. */
    _bespoke_set_canvas_locked(locked: number): void;

    // Recording (docs/wasm/samples.md#recording)
    /** Arms (1) or disarms (0) a module's main Audio output for stem recording; 1 when it changed. */
    _bespoke_set_module_stem_armed(moduleId: number, armed: number): number;
    /** JSON [{id,type,name}] of armed modules, ascending. */
    _bespoke_get_stem_armed_json(): number;
    /** A take is recording: armed modules draw a lit record dot. */
    _bespoke_set_recording_active(active: number): void;
    /** Stem taps on the UI module's engine (main-thread players); returns the taps set. */
    _bespoke_set_stem_taps(moduleIds: number, count: number): number;
    /** Planar float pointer to stem `stem`, channel 0/1, of the last block; 0 when none. */
    _bespoke_get_stem_buffer(stem: number, channel: number): number;
    /** JSON {moduleId,type,worldX,worldY} under a canvas point (CSS px); "{}" above the canvas. */
    _bespoke_drop_target_json(x: number, y: number): number;

    // MIDI channel filter + CC learn
    _bespoke_set_midi_note_channel(channel: number): void;
    _bespoke_get_midi_note_channel(): number;
    _bespoke_midi_learn_arm(moduleId: number, controlName: number): number;
    _bespoke_midi_learn_arm_at(x: number, y: number): number;
    _bespoke_midi_learn_cancel(): void;
    _bespoke_midi_learn_get_module(): number;
    _bespoke_midi_learn_get_control(): number;
    _bespoke_midi_cc_unbind(moduleId: number, controlName: number): number;
    /** JSON [{channel,cc,moduleId,control,min,max}] */
    _bespoke_get_midi_cc_map_json(): number;

    // Undo / redo
    _bespoke_undo(): number;
    _bespoke_redo(): number;
    _bespoke_get_undo_depth(): number;
    _bespoke_get_redo_depth(): number;
    _bespoke_clear_undo_history(): void;

    // Scala tuning (kind: "scl" | "kbm")
    _bespoke_scale_set_tuning(kind: number, text: number, name: number): number;
    _bespoke_scale_get_tuning_error(): number;
    _bespoke_get_note_frequency(pitch: number): number;

    // Graph notes for the MIDI output
    _bespoke_set_graph_note_capture(enabled: number): void;
    /** Pops captured notes into an Int32 buffer, four words each (MidiOutWire.h); returns how many. */
    _bespoke_drain_graph_notes(out: number, maxEvents: number): number;
    /**
     * Adds what recording clips captured to their clips: `count` records of the worklet engine
     * (twelve words each, ClipCapture.h) at `records`, then those of the UI module's own engine.
     * Returns how many were applied.
     */
    _bespoke_pump_clip_records(records: number, count: number): number;
    /** 1 when a Note processor listens to the performance instead of a cable. */
    _bespoke_performance_notes_processed(): number;
    _bespoke_get_placeholder_count(): number;

    // Script module host (?script=1)
    _bespoke_set_scripting_enabled(enabled: number): void;
    /** 0 rejected, 1 queued on the script's own cables, 2 played on the performance path. */
    _bespoke_script_note(moduleId: number, pitch: number, velocity: number, isNoteOn: number): number;
    _bespoke_script_set_control(moduleId: number, controlName: number, value: number): number;
    _bespoke_script_stopped(moduleId: number): void;
    _bespoke_get_transport_beat(): number;
    _bespoke_is_transport_playing(): number;
    /** Copies the latest `count` output samples into a HEAPF32 buffer. */
    _bespoke_copy_output_waveform(destination: number, count: number): number;
    /** Scalar FFT runs on the render thread (CPU analyzer path). */
    _bespoke_get_analyzer_cpu_fft_count(): number;
    /** WebGPU compute FFT dispatches (analyzer_fft.wgsl). */
    _bespoke_get_analyzer_gpu_fft_count(): number;
}

/** Called from C++ (wasm/src/AudioRemote.cpp) while the worklet engine plays. */
export interface BespokeAudioRemoteHooks {
    /**
     * One event record (a note, expression, a script note or a control change) for the worklet.
     * `head`: its AudioEngineEventType in the low bits, and for notes and expression the note id
     * (eventType in src/audio/engineShared.ts). false when the event ring is full (a control change
     * then republishes the graph).
     */
    event(head: number, a: number, b: number, c: number): boolean;
    /** A snapshot was published; `reset` when a patch was loaded. */
    graphChanged(reset: boolean): void;
    /** Only the clip `moduleId` plays changed. */
    clipChanged(moduleId: number): void;
}

/**
 * The slice of the Emscripten Module this build exports (EXPORTED_RUNTIME_METHODS
 * in wasm/CMakeLists.txt). Heap views and the allocator are taken from
 * @types/emscripten rather than redeclared; only members it omits are added here.
 * Only HEAP8, HEAPU8 and HEAPF32 exist at runtime: view `HEAPU8.buffer` for other
 * widths (after any call that can grow the heap).
 */
interface EmscriptenRuntime extends Pick<EmscriptenModule, 'HEAP8' | 'HEAPU8' | 'HEAPF32' | '_malloc' | '_free'> {
    calledRun?: boolean;
    onRuntimeInitialized?: () => void;
    ccall?(
        ident: string,
        returnType: 'number' | 'string' | 'boolean' | null,
        argTypes: Array<'number' | 'string' | 'boolean'>,
        args: Array<number | string | boolean>
    ): number | string | boolean | null;
    UTF8ToString(ptr: number): string;
    /** Heap-allocates a NUL-terminated copy of `str`; the caller must `_free` it. */
    stringToNewUTF8(str: string): number;
    /** The module's linear memory. Its `buffer` is replaced when the heap grows. */
    wasmMemory: WebAssembly.Memory;
}
