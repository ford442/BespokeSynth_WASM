# Runtime notes

How the browser port behaves and the constraints behind the rules in [CLAUDE.md](../../CLAUDE.md), by subsystem. The domain documents linked from each part go further.

## Renderers

The WASM build **defaults to WebGPU** when available:
- Chrome/Edge 113+
- Firefox Nightly with `dom.webgpu.enabled` = true
- Safari 17+ (experimental)

WebGL2 is **opt-in** (`?renderer=webgl`, `?webgl2=1`, the header picker, or the notice's button). If WebGPU init fails (including shader/pipeline errors, which error scopes catch in `WebGPUContext::pushErrorScopes`), the app shows a "WebGPU Unavailable" notice and does not retry on its own. A device lost after init is rebuilt on a fresh `#canvas` via `bespoke_reinit_renderer`, keeping the patch: on WebGPU once more, and on WebGL2 if that fails or the device was already lost within the last minute, which is the one automatic switch (a lost WebGL2 context is restored on WebGL2; [webgl-fallback.md](webgl-fallback.md#losing-the-gpu-after-init)). Backend text (header badge, footer) comes from `updateRendererStatus` in `src/app/initProgress.ts`; never hard-code a backend name in HTML. Both canvases are opaque, and screenshots are `canvas.toDataURL()` right after `bespoke_render()` (the unconditional draw; the render loop itself calls `bespoke_render_if_needed`, see [docs/wasm/render-scheduling.md](render-scheduling.md)); there is no C++ capture API. Force WebGL2 with `?renderer=webgl` for Playwright screenshots and agent visual inspection. `?gpuProfile=1` requests `timestamp-query` (only then, and only if the adapter has it) and shows main-pass and analyzer-FFT GPU times in a HUD and `window.__bespoke.getGpuPassTimings()`.

## Renderer selection and screenshots

| Mechanism | Example |
|-----------|---------|
| URL | `?renderer=webgl` or `?renderer=webgpu` |
| localStorage | `bespokesynth.renderer` |
| Header dropdown | Persists choice and reloads |
| Keyboard | Ctrl+Shift+R toggles backend |
| C API (before init) | `Module._bespoke_set_renderer_backend(1)` |

```js
await window.__bespoke.captureScreenshot();           // PNG download
await window.__bespoke.captureScreenshot({ x, y, width, height }); // crop
window.__bespoke.getRendererBackend();                // 'webgpu' | 'webgl'
```

Render regression scenes: `?renderTest=1` (synth voice) or `wasm/render_test.html`. `?renderTest=2` is the drum bus (drumseq → mixer → compressor). See [webgl-fallback.md](webgl-fallback.md).

## Shaders and text

Shaders are in WebGPU Shading Language (WGSL), not GLSL. Syntax differs:
- `fn` instead of `void function()`
- `let/var` instead of `uniform/varying`
- No `#version` directives

Edit `wasm/shaders/*.wgsl` directly. `scripts/embed_shaders.cmake` embeds them into a generated header at build time (`WgslSources.inc`, included by `WebGPURendererPipelines.cpp`); Dawn compiles them at runtime. There is no WGSL string literal in the renderer `.cpp`.

WebGL2 has no hand-written GLSL: after editing `render2d.wgsl`, run `npm run gen:glsl` (needs `cargo`; `tools/wgsl_to_glsl`, naga) and commit `wasm/shaders/glsl/`. CI's `glsl` job (`npm run test:glsl`) fails on a stale file. Bindings, vertex layouts and the entry points per `BatchPipeline` live in one place, `wasm/include/BespokeWasm/Render2DShaders.h`, used by both backends. Entry points reading `var<storage>` are WebGPU-only. See [docs/wasm/gpu-testing.md](gpu-testing.md).

- UI text uses an SDF atlas (`wasm/resource-pack/fonts/ui_font.bsdf`, loaded by `SdfFont`) on both backends. Re-bake with `scripts/bake_sdf_font.sh`.
- `?debugFont=pixel` (or `fontFace("pixel")`, used by the font regression panel) keeps the 5x7 pixel font.

## Audio threading

- The UI module (`BespokeSynthWASM`) runs on the **main thread**; rendering and module graph edits are driven by the TypeScript `requestAnimationFrame` loop in `src/app/renderLoop.ts`, which draws only when `bespoke_render_if_needed` finds the canvas dirty or showing live content (an idle patch draws nothing). The GPU adapter is low-power unless `?gpu=high` / localStorage `bespokesynth.gpu`. There is one page `AudioContext` (`src/audio/sharedAudioContext.ts`), created on the first gesture; nothing opens audio at load. `bespoke_get_edit_generation` lets `PatchSession` skip serializing when nothing changed. `scripts/collect_perf.py` and `tests/e2e/perf.spec.ts` produce the CI `perf` artifact.
- **Worklet engine** (`src/audio/workletEngineBackend.ts`, default when `crossOriginIsolated`, `?audio=worklet`): a second, DSP-only module (`BespokeSynthWASM_audio`, `wasm/src/AudioWorkletEngine.cpp`) runs `AudioGraphEngine` inside the AudioWorklet. The UI module posts encoded snapshots on every publish (`AudioGraphSnapshotCodec`) and decoded samples; notes go through a SharedArrayBuffer ring. Params that hold pointers must be rebound in `WasmModuleAdapter::rebindParams` (see `docs/wasm-audio.md`, Option A). Offline bounce still renders with the UI module's engine.
- **Timed notes**: `NoteMessage::timestamp` (AudioContext seconds) makes the engine split the block so a note starts on its frame (`processBlock(..., hostTimeSeconds)`, `test_timed_notes`). QWERTY/MIDI in get start times from `NoteClock` (`src/audio/noteClock.ts`); Script workers write timed notes into their own SAB ring that the worklet drains (`ScriptEngineLink`). Untimed notes and clockless hosts behave as before.
- **RT checks**: the engine block is an `AudioRtScope`; `new`/`delete` and `RtMutex` locks inside it abort in unit tests and are counted in Debug (`rtAllocations`/`rtLocks` in `getAudioHealth()`). Use `RtMutex` for any mutex the UI thread shares with audio state.
- **Worklet ring** (`src/audio/workletRingBackend.ts`, `?audio=ring`, or fallback if the engine fails): the UI module's graph runs on the main thread and fills a SAB ring up to an adaptive lookahead (`src/audio/lookahead.ts`).
- **Worklet port** (`src/audio/workletPortBackend.ts`, `?audio=port`, and the automatic choice without COOP/COEP): the same main-thread graph as the ring, but blocks reach `portPlayer.worklet.js` over its MessagePort, so no SharedArrayBuffer is needed.
- **SDL2 audio** (`?audio=sdl`, or no `AudioWorkletNode` at all) uses Emscripten's synchronous audio callback on the main thread, through a deprecated `ScriptProcessorNode`. Nothing opens it at load: the host calls `bespoke_enable_sdl_audio` on Play only after the worklet backends failed, and `bespoke_init`'s `sampleRate` (measured by `probeAudioDevice`) is what samples decode at before a backend exists. The SDL device follows the transport through `ModuleCanvas::setTransportListener` (`applyTransportToAudioDevice`), not the render loop, which stops in a hidden tab.
- **Real audio state**: `src/audio/audioStatus.ts` (`getAudioStatus()`, header chip, banner) combines AudioContext state, a clock-advance check, the `enumerateDevices` output count (Chromium only) and start errors. Don't infer "audio works" from a backend having started.
- Avoid blocking operations in audio processing paths.
- **Stop is a hard mute**: a stopped transport renders silence. Notes played while stopped fold into a per-key final state that plays once on Play (no burst). A full note ring drops the newest note (`noteDropCount`). On the worklet engine's event ring (`EventRingWriter`, `engineShared.ts`) note-offs and script clears are never dropped: they queue and are written in order once the worklet has room.
- **Fan-in**: no cable limit; plan steps index flat input vectors sized at compile (see `docs/wasm-audio.md#fan-in`).
- **Feedback**: a cable that closes a loop (connection order decides which) becomes a `PlanFeedbackLine` delayed exactly 128 frames, drawn dashed; loops no longer silence the patch. See `docs/wasm/audio.md#feedback-cables`.
- **Control period**: every block is cut into pieces on a 128-frame grid counted from Play (`kControlPeriodFrames`), so block-rate controls change at the same frames at any host block size and a patch renders bit-identically live (worklet, 128/512/1024-frame hosts) and offline. `test_engine_acceptance` checks it on the `feedback-loop` demo and times a 64-node patch. See `docs/wasm/audio.md#control-period-live-and-offline`.
- **Ramps and latency**: a smoothed `kParamAudioRate` control glides per sample within a piece (`PieceRamp`); delay time crossfades on a jump. An adapter reporting `latencySamples(params)` (vocoder, oversampling) makes the plan delay parallel paths to meet it (`audioInputDelays`, `AudioGraphLatency.cpp`); a control that latency reads is `kParamRepublish` (republishes, takes no modulation). See `docs/wasm/audio.md#latency-compensation`.
- **Sound quality**: the oscillator's saw and square are PolyBLEP (`dsp/BlepOscillator.h`, WASM-owned; desktop `Source/Oscillator` untouched). `waveshaper`, `distortion` and `fmsynth` have `oversample` off / 2x / 4x (`dsp/Oversampler.h`). See `docs/wasm/audio.md#band-limiting-and-oversampling`.
- **Voices and releases**: no voice may start, stop or be stolen in one sample (`test_voice_clicks`); use `VoiceAllocator.h` / `PolyVoiceAdapter.h`, `dsp::Envelope` and `dsp::StealTail`. A source rings for the longest release of the ADSRs after it: the plan finds them (`PlanStep::releaseEnvelopes`, `WasmModuleAdapter::voiceReleaseMs`), so the oscillator has no release control. See `docs/wasm/audio.md#voices-and-releases`.
- **Control fast path**: control changes travel as `ParamChange` records (SPSC queue / worklet events ring) applied at block start; only topology changes republish and recompile. Adapter params are `constexpr ParamDescriptor` tables (`WasmParams.h`, ids stable) - add a row there, not a hand-written name switch. See `docs/wasm/audio.md#params-and-the-control-fast-path`.
- **Recording**: Rec records what the engine renders (master, armed stems, notes as `.mid`) to OPFS through a dedicated Worker (`src/recording/`, `takeWriter.worker.js`); the worklet engine writes frames into a SAB ring itself, main-thread players tap each block. Stem taps (`AudioGraphEngine::setStemTaps`) are copied in `runAudioStep` from preallocated buffers. See `docs/wasm/samples.md#recording`.
- **Resource lifetime**: samples are addressed by `SampleHandle` (id + generation); `SampleStore` and `LooperArenaPool` evict unpinned buffers LRU against a 256 MB budget after the engine has moved past every snapshot that named them (`ResourceLifetime.h`, `docs/wasm/samples.md`). Report new resources from `WasmModuleAdapter::collectResources`.

## Module loading

The WASM module is loaded **asynchronously**. TypeScript must wait for:
1. Script element load
2. Factory function or `Module.onRuntimeInitialized`
3. Canvas to be ready

Check `src/index.ts` for error handling around module initialization.

## Heap and host strings

- The heap starts at 32 MB and may grow to the `-sMAXIMUM_MEMORY` cap (2 GiB, `wasm/CMakeLists.txt`). Growth replaces `Module.HEAP*`/`wasmMemory.buffer`, so read views after any call that can allocate rather than caching them.
- Pass strings to C with `module.stringToNewUTF8(str)` and `module._free(ptr)` (`withCStrings` in `src/app/wasmStrings.ts`). `allocateUTF8` is deprecated and no longer exported. The typed surface lives in `wasm/types/bespoke-synth.d.ts`; heap views come from `@types/emscripten`. At runtime only `HEAP8`, `HEAPF32` and `HEAPU8` are exported (`EXPORTED_RUNTIME_METHODS`); the d.ts declares only those, so view `HEAPU8.buffer` as an `Int32Array` after the call (as `src/app/graphMidiOut.ts` does). `_malloc` returns 0 once the heap cannot grow; use `wasmMalloc` (`src/app/wasmStrings.ts`), which throws.

## File system

The WASM runtime has a virtual file system, not direct filesystem access:
- User audio files are imported through the TS shell (drag-and-drop or file picker) and decoded in C++
- Sample bytes persist in the Origin Private File System, keyed by content hash
- Patch JSON stores `extras.sampleHash` references, not PCM
- Use IndexedDB for patch metadata (`src/patchStorage.ts`)
- Use Fetch API for remote assets

## Web MIDI

Browser MIDI is implemented in `src/midi.ts` (device enumeration, permission handling, output + `?midiClock=1` clock) and wired through the header **MIDI** control (`src/ui/midiPanel.ts`: channel filter, output port, QWERTY piano toggle). Note/CC events are forwarded to `_bespoke_midi_note_on`, `_bespoke_midi_note_off`, and `_bespoke_midi_cc` in the WASM bridge. Shift-click a control for CC learn (maps persist in patch JSON).

## Live instrument surfaces

See [docs/wasm/live-instrument.md](live-instrument.md). In short:
- **QWERTY piano** (`src/app/qwertyPiano.ts`) keys off `KeyboardEvent.code` and feeds the same path as MIDI in.
- **Per-note expression (MPE)**: a note id names a gesture (finger or pointer, 0 = none), and pitch bend, pressure and slide are addressed to it. `src/mpe/` decodes and encodes MPE; `NoteExpression.h` and `dsp/VoiceExpression.h` are the engine side. A note processor must pass ids and Expression events on (`gestureOf`, `pushOff`, `pushExpression`). See [docs/wasm/audio.md#per-note-expression](audio.md#per-note-expression).
- **Undo/redo** is a structured command stack (`wasm/include/BespokeWasm/UndoStack.h`, `ModuleCanvas::undo/redo`). New canvas edits must go through `createModule`/`deleteModule`/`connectModules`/`setModuleControlValue` (or record a command) to be undoable; bypass / minimize / rename are `SetAttribute` commands, and multi-module edits record one `Group`. Automation writes pass `recordUndo=false`.
- **Canvas editing** (selection, z-order, clipboard as patch JSON, context menu, comments, find, zoom to fit): see [docs/wasm/live-instrument.md#canvas-editing](live-instrument.md#canvas-editing). Hit tests and drawing share geometry (`zOrder()`, `CableCurve`, `Module::portWorldX/Y`, `Module::controlRect`); keep them shared.
- **Per-parameter modulation**: a cable onto a control has destination port `paramPort(id)`, a depth and a polarity (`ModuleCanvas::connectModulation`, drop on a control, Alt-drag for depth). Depth changes take the control fast path. Flag a control `kParamAudioRate` only if `processAudio` reads `paramSignal(context, id)`. See [docs/wasm/audio.md#per-parameter-modulation](audio.md#per-parameter-modulation).
- **Generated panels**: adapters are DSP only. A type with no entry in `wasm/src/UiModuleFactories.cpp` gets a `SliderPanelModule` built from its `ParamDescriptor`s (`.label`, `.display`, `.choices`, `.logarithmic`) by `ModuleFactory`; MIDI learn ranges come from the same descriptors. CMake builds `bespoke_dsp` (engine + adapters, all three targets) and `bespoke_ui` (canvas, panels, fonts; app and tests), see [docs/wasm/module-porting.md](module-porting.md#dsp-and-ui).
- **Engine state is pre-sized on the UI thread** after every snapshot publish (`AudioGraphEngine::prepareRuntimeStates` via `ModuleCanvas::setSnapshotListener`). Each module's runtime state is its own allocation (never moved by other modules' publishes, freed when its module leaves). Don't add allocations to `processBlock`. The worklet engine takes samples in acknowledged 256 KB chunks (`sampleChunk` / `sampleAck`).
- **Scala tunings** use `libs/tuning-library` (git submodule). Only `wasm/src/TuningTable.cpp` is built with `-fwasm-exceptions`, and audio reads `GraphMusicScale::noteFrequency`.
- **Input** uses Pointer Events (`bespoke_pointer_*`) for mouse, touch, and pen. Pinch and long-press are recognized in `src/app/inputBridge.ts`.
- **Note processors and MIDI out**: `chorder`, `arpeggiator`, `notefilter` and `noterouter` are `WasmAudioRole::NoteProcessor` adapters (`processNotes`, planned upstream-first). The engine queues the notes it plays for the selected Web MIDI port (`setMidiOutCapture`); `GraphNotePump` in `src/app/graphMidiOut.ts` drains them, and `PerformanceEcho` keeps QWERTY/MIDI-in notes from going out twice. Loading a patch resets the live engine in place (`resetAudioGraphEngineForPatch`) - never swap in a fresh `AudioGraphEngine`, which would not be prepared. Unknown saved types load as `PlaceholderModule`s (see `docs/wasm/audio.md`).
- **Script module** (`?script=1`) runs user JS in a sandboxed worker (`src/script/`). There is no `eval`/`Function` on the main thread.
- **Module help**: `scripts/bake_module_help.py` bakes `resource/tooltips_*.txt` plus `scripts/module_help_wasm.txt` into `resource-pack/help/module_help.json` (`ModuleHelp`). The spawn menu shows descriptions; hovering a control or title bar shows its tooltip (`Module::controlNameAt`, so give new modules an override when controls aren't sliders). Locale comes from `navigator.language`. Give a new module a description and a tooltip per control: CI's `--check` requires that for wave-4 modules and a coverage floor (`MIN_COVERAGE`) for the rest.
- **Demo gallery** (`src/ui/demoGallery.ts`) lists `resource-pack/demos/`, written by `scripts/gen_demos.py`. Each demo is a golden render in `wasm/tests/golden/demos.json` (`test_golden_demos`).
- **Desktop `.bsk` import** (`DesktopSavestate.cpp`, `bespoke_import_desktop_savestate`) maps desktop types and params through `kTypeMap`; everything else loads as a labelled placeholder that round-trips.

## Patch loading, sessions and recovery

See [docs/wasm/patches-and-sessions.md](patches-and-sessions.md). In short:
- **No C++ exceptions in the WASM build**, so a `try/catch` around `std::stod` and friends protects nothing. `WasmJson.h` validates the grammar and uses `strtod`; every load path ends in `ModuleCanvas::applyStateSnapshot`, which clamps controls against their `ParamDescriptor` (`sanitizeParamValue`). Anything a user can hand the app as a file is a fuzz input (`wasm/tests/fuzz/`, CI `fuzz` job).
- **One `PatchSession`** (`src/patch/patchSession.ts`) says which patch is open, whether it is dirty and whether it is unsaved. Every way of replacing the patch goes through `PatchSessionController` (it prompts before discarding unsaved work); save and auto-save only write to `session.id`. Don't call `bespoke_load_state_json` directly from UI code.
- **Recovery is always on**: a snapshot every 1.5 s plus a flush on hide, restored at startup. A test that reloads and expects a fresh patch must use `gotoApp(page, 'recover=0')`. `?recover=0` also turns writing off.
- **IndexedDB promises resolve on transaction `oncomplete`**, not request `onsuccess` (a quota failure aborts the transaction afterwards).
- App shutdown is on `pagehide` (skipped when `persisted`), not `beforeunload`.

## Cross-origin isolation

The dev server sets COOP/COEP headers to enable SharedArrayBuffer:
```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

This is required for high-resolution timing. Local dev works; production deployment must maintain these headers.

## Debugging

1. Open DevTools (F12 in Chrome)
2. **Console** tab shows `console.log()` from both TypeScript and C++ code
3. **Sources** tab shows source maps for TypeScript (if `--mode development`)
4. **Performance** tab can profile rendering and audio callbacks

C++ `console.log()` is available via Emscripten's `std::cout`:
```cpp
#include <iostream>
std::cout << "Debug message: " << value << std::endl;
```

Output appears in browser console.

| Problem | Diagnosis |
|---------|-----------|
| "WebGPU not available" | Browser doesn't support WebGPU. Use Chrome 113+ or Edge. |
| Blank canvas | Check browser console for errors. Verify `bespoke_init()` returned 0 (success). |
| Silent audio | Audio may be muted by browser. Check volume in browser controls. |
| Shader compilation errors | Check `wasm/shaders/render2d.wgsl` for WGSL syntax errors. |
| Module load timeout | WASM download/parse took too long. Check network in DevTools. |
