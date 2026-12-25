# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Quick Start

### Development Environment
- **Node.js**: 22.15+ required (check via `node --version`; unit tests use `--experimental-strip-types`)
- **npm**: 9+ (check via `npm --version`)
- **Emscripten SDK**: Required for WASM builds (see [Building WASM](#building-wasm))

### Common Commands

**TypeScript/Web Development**:
```bash
npm install                 # Install dependencies (run once)
npm run build              # Full build: WASM + TypeScript + Webpack
npm run build:web-only     # Rebuild the web bundle only, no WASM (faster iteration)
npm run dev                # Start dev server at http://localhost:8080
npm run serve              # Serve dist/ on port 8000 with COOP/COEP (AudioWorklet works)
npm run lint               # Run ESLint on TypeScript
npm run type-check         # Run TypeScript type checker
npm run clean              # Remove dist/, build outputs
```

**WASM Development**:
```bash
cd wasm && ./build.sh      # Build WASM module (requires Emscripten)
cd wasm && ./codespace_build.sh  # Build in GitHub Codespaces
```

## Architecture Overview

### Two Distinct Code Paths

This project maintains **two separate implementations**:

1. **Desktop Build** (`Source/` directory)
   - Full BespokeSynth using JUCE framework
   - C++ audio processing
   - NanoVG vector graphics
   - Mostly not part of the WASM build (see below)

2. **WASM/Web Build** (`wasm/` directory)
   - Simplified port for browser
   - Emscripten toolchain
   - WebGPU rendering
   - SDL2 audio backend
   - Own modules, UI, rendering and audio graph, but **not fully independent** of `Source/`: `wasm/CMakeLists.txt` compiles 18 desktop `Source/*.cpp` DSP/utility files into the UI module (`CORE_SOURCES`: `SynthGlobals`, `OpenFrameworksPort`, `ChannelBuffer`, `RollingBuffer`, `ADSR`, `BiquadFilter`, `Oscillator`, `LFO`, `Scale`, `Transport`, `MathUtils`, `Ramp`, `PerlinNoise`, `PeakTracker`, `JumpBlender`, `Curve`, `FileStream`, `ModulationChain`), and `BiquadFilter`/`Oscillator` into the AudioWorklet engine and the C++ unit tests. `Source/` is also on the include path.

**Key Constraint**: Most of `Source/` (modules, UI, JUCE integration) does not apply to WASM; the WASM build has its own modules (`WasmModuleAdapter`s), rendering, and audio systems. The shared DSP files above do, so a change to one of them changes both builds and must stay WASM-safe (see [docs/wasm/module-porting.md](docs/wasm/module-porting.md)).

### Layered Architecture

```
┌─────────────────────────────────────────┐
│  TypeScript/JavaScript (src/)           │
│  - UI orchestration                     │
│  - WASM module initialization           │
│  - Canvas management                    │
└──────────┬────────────────────────────┬─┘
           │                            │
           ▼                            ▼
┌──────────────────────┐    ┌──────────────────────┐
│  WebGPU Renderer     │    │  SDL2 Audio Backend  │
│  (WebGPURenderer.cpp)│    │  (SDL2AudioBackend)  │
│  - Shader compilation│    │  - Sample callback   │
│  - 2D rendering      │    │  - Buffer management │
└──────────┬───────────┘    └──────────┬───────────┘
           │                            │
           └────────────┬───────────────┘
                        ▼
            ┌─────────────────────────┐
            │  WasmBridge (C API)     │
            │  - Module management    │
            │  - Input handling       │
            │  - State queries        │
            └─────────────────────────┘
```

### Key Directories

| Directory | Purpose |
|-----------|---------|
| `src/` | TypeScript entry point and web app shell |
| `wasm/src/` | WASM C++ implementation (rendering, audio, bridge) |
| `wasm/include/` | C++ headers for WASM components |
| `wasm/shaders/` | WebGPU shaders (WGSL) for UI rendering |
| `wasm/types/` | TypeScript type definitions for WASM API |
| `Source/` | Desktop build source (not used in WASM) |
| `libs/` | Dependencies (JUCE, Emscripten, etc.) |
| `dist/` | Build output directory (webpack + WASM artifacts) |
| `wasm/dist/` | WASM build artifacts (JS glue code + .wasm binary) |

## Building WASM

### Prerequisites

1. Install the pinned Emscripten SDK (see `.emscripten-version`, currently **6.0.12**):
   ```bash
   git clone https://github.com/emscripten-core/emsdk.git
   cd emsdk
   EMSCRIPTEN_VERSION="$(tr -d '[:space:]' < /path/to/BespokeSynth_WASM/.emscripten-version)"
   ./emsdk install "$EMSCRIPTEN_VERSION"
   ./emsdk activate "$EMSCRIPTEN_VERSION"
   source ./emsdk_env.sh  # Required before every build
   ```

2. Verify installation:
   ```bash
   emcc --version  # Should show 6.0.3 or newer (emdawnwebgpu required)
   ```

### Building Steps

1. Activate Emscripten:
   ```bash
   source /path/to/emsdk/emsdk_env.sh
   ```

2. Run build:
   ```bash
   npm run build          # Full build including WASM
   # or
   npm run build:wasm     # WASM only
   ```

3. Output files:
   - `wasm/dist/index.html` - Entry page
   - `wasm/dist/BespokeSynthWASM.js` - JavaScript glue code
   - `wasm/dist/BespokeSynthWASM.wasm` - WebAssembly binary (~1.4 MB)
   - `wasm/dist/BespokeSynthWASM_audio.js` / `.wasm` - DSP-only engine loaded into the AudioWorklet (~0.5 MB)

### Codespaces & Quick Builds

In GitHub Codespaces or environments without persistent Emscripten:
```bash
cd wasm && ./codespace_build.sh
```

This installs Emscripten and builds in one step.

## Development Workflow

### Web Development (Fastest Iteration)

When working on TypeScript/UI only (no WASM changes):

```bash
# 1. Initial setup
npm install

# 2. Run dev server with hot reload
npm run dev
# Opens http://localhost:8080 in browser

# 3. Edit TypeScript files in src/
# Changes hot-reload automatically in browser
```

The dev server runs webpack dev server with:
- TypeScript compilation
- CSS preprocessing
- Hot module replacement
- Source maps for debugging

### WASM Development

When modifying C++ (`wasm/src/`) or shaders:

```bash
# 1. Ensure Emscripten is sourced
source /path/to/emsdk/emsdk_env.sh

# 2. Build WASM
npm run build:wasm
# OR manually:
cd wasm && ./build.sh

# 3. Rebuild web side (TypeScript remains unchanged)
npm run build:web-only

# 4. Serve and test
npm run serve
# Open http://localhost:8000 in browser
```

### Full Clean Build

When you encounter build artifacts issues:

```bash
npm run clean:all       # Remove node_modules, dist, build artifacts
npm install             # Reinstall dependencies
npm run build           # Full rebuild
npm run dev
```

## WASM Module Initialization

### Initialization Sequence

The TypeScript entry point (`src/index.ts`) loads and initializes the WASM module in stages:

1. **WASM Script Load** (`loadWasmModule`)
   - Dynamically injects `wasm/BespokeSynthWASM.js`
   - Waits for factory function or Module initialization

2. **WebGPU Setup** (in C++)
   - Create GPU instance
   - Request adapter and device
   - Compile shader pipelines

3. **Audio Initialization**
   - Configure SDL2 audio backend
   - Set sample rate (typically 44100 Hz)
   - Set buffer size (typically 512 or 1024)

4. **Control Creation**
   - Instantiate knobs, sliders, and other UI elements

### WASM API (C Functions)

Exported functions in `WasmBridge.h`:

```c
// Lifecycle
int bespoke_init(int width, int height, int sampleRate, int bufferSize);
void bespoke_process_events(void);
void bespoke_shutdown(void);

// Audio
void bespoke_process_audio(void);
void bespoke_set_sample_rate(int sampleRate);
void bespoke_set_buffer_size(int bufferSize);

// Rendering
void bespoke_render(void);
void bespoke_resize(int width, int height, int pixelWidth, int pixelHeight, float pixelRatio);

// Input
void bespoke_mouse_move(int x, int y);
void bespoke_mouse_down(int x, int y, int button);
void bespoke_mouse_up(int x, int y, int button);
void bespoke_key_down(int keyCode, int modifiers);

// Module control
int bespoke_create_module(const char* type, float x, float y);
void bespoke_delete_module(int moduleId);
void bespoke_set_control_value(int moduleId, const char* name, float value);
float bespoke_get_control_value(int moduleId, const char* name);
```

### TypeScript-C++ Binding

The TypeScript module loads WASM functions via the Emscripten Module object:

```typescript
// Access WASM functions from TypeScript
const Module = await loadWasmModule(canvas);

// Call exported C functions
const initResult = Module._bespoke_init(width, height, sampleRate, bufferSize);
Module._bespoke_render();
Module._bespoke_mouse_down(x, y, button);
```

## Key Implementation Files

### TypeScript/Web (`src/`)
- **`index.ts`** - Main entry point, WASM loader, BespokeSynthApp class
- **`index.html`** - HTML template (minimal, mostly generated by webpack)
- **`styles.css`** - Global styles and layout

### WASM Bridge & Core (`wasm/src/`)
- **`WasmBridge.cpp`** - C API implementation (exported functions)
- **`WasmMain.cpp`** - WASM entry point and main loop
- **`BatchedRenderer2D.cpp`** - Geometry shared by both backends (paths, text, SDF shapes, dot grid), growable per-frame vertex buffer
- **`WebGPURenderer.cpp`** - WebGPU frame submission over `BatchedRenderer2D`
- **`WebGPURendererPipelines.cpp`** - Pipelines, bind group, SDF atlas texture, analyzer compute pass
- **`WebGPUContext.cpp`** - WebGPU device initialization
- **`SDL2AudioBackend.cpp`** - Audio callback and buffer management
- **`AudioWorkletEngine.cpp`** - C API of the AudioWorklet engine module (`bespoke_audio_*`, exports in `wasm/exports_audio.txt`)
- **`AudioGraphSnapshotCodec.cpp`** - Snapshot wire format between the two modules
- **`WidgetPainter.cpp`** - Knobs, sliders, cables, meters and scopes, drawn once over `Renderer2D` primitives (`drawQuad(ShaderKind, ...)`, paths, text); the backends only map `ShaderKind`s to their pipelines. `tests/RecordingRenderer.h` records calls for unit tests

### WASM Headers (`wasm/include/`)
- **`WasmBridge.h`** - C API declarations
- **`WebGPURenderer.h`** - Renderer interface
- **`WebGPUContext.h`** - GPU context wrapper
- **`SDL2AudioBackend.h`** - Audio backend interface

### Build Configuration
- **`wasm/CMakeLists.txt`** - WASM build recipe
- **`webpack.config.js`** - TypeScript/web bundling
- **`tsconfig.json`** - TypeScript compiler options
- **`eslint.config.mjs`** - Linting rules (ESLint 9 flat config, type-aware)

### Shaders (`wasm/shaders/`)
- **`render2d.wgsl`** - All WebGPU render shaders
  - Vertex and fragment shaders for UI controls
  - Knob, slider, button rendering
  - SDF text (`fs_sdf_text`) and 5x7 pixel text (`fs_pixel_text`)
  - Live scope/spectrum (`fs_live_waveform`, `fs_live_spectrum`) reading GPU buffers
- **`analyzer_fft.wgsl`** - Compute FFT for the docked analyzer (WebGPU only; WebGL2 uses `AudioAnalysis::computeSpectrum`)
- **`glsl/`** - GLSL ES 3.00 generated from `render2d.wgsl` for WebGL2 (`npm run gen:glsl`; do not edit)

### Text
- UI text uses an SDF atlas (`wasm/resource-pack/fonts/ui_font.bsdf`, loaded by `SdfFont`) on both backends. Re-bake with `scripts/bake_sdf_font.sh`.
- `?debugFont=pixel` (or `fontFace("pixel")`, used by the font regression panel) keeps the 5x7 pixel font.

## Important Constraints & Gotchas

### 1. WebGPU Capability (with WebGL2 fallback)

The WASM build **defaults to WebGPU** when available:
- Chrome/Edge 113+
- Firefox Nightly with `dom.webgpu.enabled` = true
- Safari 17+ (experimental)

WebGL2 is **opt-in** (`?renderer=webgl`, `?webgl2=1`, the header picker, or the notice's button). If WebGPU init fails (including shader/pipeline errors, which error scopes catch in `WebGPUContext::pushErrorScopes`), the app shows a "WebGPU Unavailable" notice and does not retry on its own. The one automatic switch is a device lost after init: the renderer moves to WebGL2 on a fresh `#canvas` via `bespoke_reinit_renderer(1)`, keeping the patch (a lost WebGL2 context is restored the same way). Backend text (header badge, footer) comes from `updateRendererStatus` in `src/app/initProgress.ts`; never hard-code a backend name in HTML. Both canvases are opaque, and screenshots are `canvas.toDataURL()` right after `bespoke_render()` (the unconditional draw; the render loop itself calls `bespoke_render_if_needed`, see [docs/wasm/render-scheduling.md](docs/wasm/render-scheduling.md)); there is no C++ capture API. Force WebGL2 with `?renderer=webgl` for Playwright screenshots and agent visual inspection. `?gpuProfile=1` requests `timestamp-query` (only then, and only if the adapter has it) and shows main-pass and analyzer-FFT GPU times in a HUD and `window.__bespoke.getGpuPassTimings()`.

### 1b. Renderer selection & screenshots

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

Render regression scenes: `?renderTest=1` (synth voice) or `wasm/render_test.html`. `?renderTest=2` is the drum bus (drumseq → mixer → compressor), `?renderTest=3` every widget, cables and clip rects. See [docs/webgl-fallback.md](docs/webgl-fallback.md).

**Canvas size**: `CanvasHost.resize()` (`computeCanvasSize`, `src/app/canvasSize.ts`) is the only place that sizes the canvas, from `devicePixelContentBoxSize` and the render scale (`?scale=`, footer picker). C++ gets the exact backing size through `bespoke_resize` and never asks the page. `?color=p3|hdr` is WebGPU only; every fragment shader must return through `present()` or `present_vivid()`. Pipelines compile asynchronously, basic ones first: wait for `getRenderStats().pendingPipelines === 0` before reading pixels. See [docs/wasm/gpu-context.md](docs/wasm/gpu-context.md#hidpi--devicepixelratio).

**Edges and cables**: shader edges use the derivative helpers in `render2d.wgsl` with `shape.xy` (widget size in px), never a fixed uv `smoothstep`. All cables of a frame go through one `WidgetPainter::drawCables` call (glows, then cores). See [docs/wasm/gpu-testing.md](docs/wasm/gpu-testing.md#anti-aliasing).

### 2. Shader Language: WGSL

Shaders are in WebGPU Shading Language (WGSL), not GLSL. Syntax differs:
- `fn` instead of `void function()`
- `let/var` instead of `uniform/varying`
- No `#version` directives

Edit `wasm/shaders/*.wgsl` directly. `scripts/embed_shaders.cmake` embeds them into a generated header at build time (`WgslSources.inc`, included by `WebGPURendererPipelines.cpp`); Dawn compiles them at runtime. There is no WGSL string literal in the renderer `.cpp`.

WebGL2 has no hand-written GLSL: after editing `render2d.wgsl`, run `npm run gen:glsl` (needs `cargo`; `tools/wgsl_to_glsl`, naga) and commit `wasm/shaders/glsl/`. CI's `glsl` job (`npm run test:glsl`) fails on a stale file. Bindings and the entry point per `BatchPipeline` live in one table, `wasm/include/BespokeWasm/Render2DShaders.h`, used by both backends. Entry points reading `var<storage>` are WebGPU-only. See [docs/wasm/gpu-testing.md](docs/wasm/gpu-testing.md).

### 3. Audio Threading Model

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

### 4. WASM Module Instantiation

The WASM module is loaded **asynchronously**. TypeScript must wait for:
1. Script element load
2. Factory function or `Module.onRuntimeInitialized`
3. Canvas to be ready

Check `src/index.ts` for error handling around module initialization.

### 4b. Heap and host strings

- The heap starts at 32 MB and may grow to the `-sMAXIMUM_MEMORY` cap (2 GiB, `wasm/CMakeLists.txt`). Growth replaces `Module.HEAP*`/`wasmMemory.buffer`, so read views after any call that can allocate rather than caching them.
- Pass strings to C with `module.stringToNewUTF8(str)` and `module._free(ptr)` (`withCStrings` in `src/app/wasmStrings.ts`). `allocateUTF8` is deprecated and no longer exported. The typed surface lives in `wasm/types/bespoke-synth.d.ts`; heap views come from `@types/emscripten`. At runtime only `HEAP8`, `HEAPF32` and `HEAPU8` are exported (`EXPORTED_RUNTIME_METHODS`); the d.ts declares only those, so view `HEAPU8.buffer` as an `Int32Array` after the call (as `src/app/graphMidiOut.ts` does). `_malloc` returns 0 once the heap cannot grow; use `wasmMalloc` (`src/app/wasmStrings.ts`), which throws.

### 5. File System Sandboxing

The WASM runtime has a virtual file system, not direct filesystem access:
- User audio files are imported through the TS shell (drag-and-drop or file picker) and decoded in C++
- Sample bytes persist in the Origin Private File System, keyed by content hash
- Patch JSON stores `extras.sampleHash` references, not PCM
- Use IndexedDB for patch metadata (`src/patchStorage.ts`)
- Use Fetch API for remote assets

### 6. Web MIDI

Browser MIDI is implemented in `src/midi.ts` (device enumeration, permission handling, output + `?midiClock=1` clock) and wired through the header **MIDI** control (`src/ui/midiPanel.ts`: channel filter, output port, QWERTY piano toggle). Note/CC events are forwarded to `_bespoke_midi_note_on`, `_bespoke_midi_note_off`, and `_bespoke_midi_cc` in the WASM bridge. Shift-click a control for CC learn (maps persist in patch JSON).

### 6b. Live instrument surfaces

See [docs/wasm/live-instrument.md](docs/wasm/live-instrument.md). In short:
- **QWERTY piano** (`src/app/qwertyPiano.ts`) keys off `KeyboardEvent.code` and feeds the same path as MIDI in.
- **Per-note expression (MPE)**: a note id names a gesture (finger or pointer, 0 = none), and pitch bend, pressure and slide are addressed to it. `src/mpe/` decodes and encodes MPE; `NoteExpression.h` and `dsp/VoiceExpression.h` are the engine side. A note processor must pass ids and Expression events on (`gestureOf`, `pushOff`, `pushExpression`). See [docs/wasm/audio.md#per-note-expression](docs/wasm/audio.md#per-note-expression).
- **Undo/redo** is a structured command stack (`wasm/include/BespokeWasm/UndoStack.h`, `ModuleCanvas::undo/redo`). New canvas edits must go through `createModule`/`deleteModule`/`connectModules`/`setModuleControlValue` (or record a command) to be undoable; bypass / minimize / rename are `SetAttribute` commands, and multi-module edits record one `Group`. Automation writes pass `recordUndo=false`.
- **Canvas editing** (selection, z-order, clipboard as patch JSON, context menu, comments, find, zoom to fit): see [docs/wasm/live-instrument.md#canvas-editing](docs/wasm/live-instrument.md#canvas-editing). Hit tests and drawing share geometry (`zOrder()`, `CableCurve`, `Module::portWorldX/Y`, `Module::controlRect`); keep them shared.
- **Per-parameter modulation**: a cable onto a control has destination port `paramPort(id)`, a depth and a polarity (`ModuleCanvas::connectModulation`, drop on a control, Alt-drag for depth). Depth changes take the control fast path. Flag a control `kParamAudioRate` only if `processAudio` reads `paramSignal(context, id)`. See [docs/wasm/audio.md#per-parameter-modulation](docs/wasm/audio.md#per-parameter-modulation).
- **Generated panels**: adapters are DSP only. A type with no entry in `wasm/src/UiModuleFactories.cpp` gets a `SliderPanelModule` built from its `ParamDescriptor`s (`.label`, `.display`, `.choices`, `.logarithmic`) by `ModuleFactory`; MIDI learn ranges come from the same descriptors. CMake builds `bespoke_dsp` (engine + adapters, all three targets) and `bespoke_ui` (canvas, panels, fonts; app and tests), see [docs/wasm/module-porting.md](docs/wasm/module-porting.md#dsp-and-ui).
- **Engine state is pre-sized on the UI thread** after every snapshot publish (`AudioGraphEngine::prepareRuntimeStates` via `ModuleCanvas::setSnapshotListener`). Each module's runtime state is its own allocation (never moved by other modules' publishes, freed when its module leaves). Don't add allocations to `processBlock`. The worklet engine takes samples in acknowledged 256 KB chunks (`sampleChunk` / `sampleAck`).
- **Scala tunings** use `libs/tuning-library` (git submodule). Only `wasm/src/TuningTable.cpp` is built with `-fwasm-exceptions`, and audio reads `GraphMusicScale::noteFrequency`.
- **Input** uses Pointer Events (`bespoke_pointer_*`) for mouse, touch, and pen. Pinch and long-press are recognized in `src/app/inputBridge.ts`.
- **Note processors and MIDI out**: `chorder`, `arpeggiator`, `notefilter` and `noterouter` are `WasmAudioRole::NoteProcessor` adapters (`processNotes`, planned upstream-first). The engine queues the notes it plays for the selected Web MIDI port (`setMidiOutCapture`); `GraphNotePump` in `src/app/graphMidiOut.ts` drains them, and `PerformanceEcho` keeps QWERTY/MIDI-in notes from going out twice. Loading a patch resets the live engine in place (`resetAudioGraphEngineForPatch`) - never swap in a fresh `AudioGraphEngine`, which would not be prepared. Unknown saved types load as `PlaceholderModule`s (see `docs/wasm/audio.md`).
- **Script module** (`?script=1`) runs user JS in a sandboxed worker (`src/script/`). There is no `eval`/`Function` on the main thread.
- **Module help**: `scripts/bake_module_help.py` bakes `resource/tooltips_*.txt` plus `scripts/module_help_wasm.txt` into `resource-pack/help/module_help.json` (`ModuleHelp`). The spawn menu shows descriptions; hovering a control or title bar shows its tooltip (`Module::controlNameAt`, so give new modules an override when controls aren't sliders). Locale comes from `navigator.language`. Give a new module a description and a tooltip per control: CI's `--check` requires that for wave-4 modules and a coverage floor (`MIN_COVERAGE`) for the rest.
- **Demo gallery** (`src/ui/demoGallery.ts`) lists `resource-pack/demos/`, written by `scripts/gen_demos.py`. Each demo is a golden render in `wasm/tests/golden/demos.json` (`test_golden_demos`).
- **Desktop `.bsk` import** (`DesktopSavestate.cpp`, `bespoke_import_desktop_savestate`) maps desktop types and params through `kTypeMap`; everything else loads as a labelled placeholder that round-trips.

### 6c. Patch loading, sessions and recovery

See [docs/wasm/patches-and-sessions.md](docs/wasm/patches-and-sessions.md). In short:
- **No C++ exceptions in the WASM build**, so a `try/catch` around `std::stod` and friends protects nothing. `WasmJson.h` validates the grammar and uses `strtod`; every load path ends in `ModuleCanvas::applyStateSnapshot`, which clamps controls against their `ParamDescriptor` (`sanitizeParamValue`). Anything a user can hand the app as a file is a fuzz input (`wasm/tests/fuzz/`, CI `fuzz` job).
- **One `PatchSession`** (`src/patch/patchSession.ts`) says which patch is open, whether it is dirty and whether it is unsaved. Every way of replacing the patch goes through `PatchSessionController` (it prompts before discarding unsaved work); save and auto-save only write to `session.id`. Don't call `bespoke_load_state_json` directly from UI code.
- **Recovery is always on**: a snapshot every 1.5 s plus a flush on hide, restored at startup. A test that reloads and expects a fresh patch must use `gotoApp(page, 'recover=0')`. `?recover=0` also turns writing off.
- **IndexedDB promises resolve on transaction `oncomplete`**, not request `onsuccess` (a quota failure aborts the transaction afterwards).
- App shutdown is on `pagehide` (skipped when `persisted`), not `beforeunload`.

### 7. VST Plugin Hosting Unavailable

The WASM build does not support VST2/VST3 plugin hosting (desktop-only feature).

### 8. Cross-Origin Policy

The dev server sets COOP/COEP headers to enable SharedArrayBuffer:
```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

This is required for high-resolution timing. Local dev works; production deployment must maintain these headers.

## Linting & Type Checking

### ESLint

```bash
npm run lint            # Check all TypeScript files
npm run lint -- --fix   # Auto-fix issues where possible
```

Configured in `eslint.config.mjs` (ESLint 9 flat config + `typescript-eslint` 8, type-aware via `tsconfig.json` and `tsconfig.tests.json`). `no-unnecessary-condition` and `no-floating-promises` are errors: call `module._bespoke_*()` directly (everything in `wasm/exports.txt` is always exported, and `npm run test:exports` checks the d.ts against it).

### WASM size budget

`npm run test:size` (`scripts/check_wasm_size.py`) gzips the release `.wasm` files in `wasm/dist` against `wasm/size-budget.json`. It warns over budget and fails more than 10% over. Record a raised allowance in `docs/wasm/module-porting.md`.

### Tests

```bash
npm run test:unit:js    # Node unit tests (strip-types; tests/unit/support/ts-resolve.mjs resolves extensionless imports)
npm run test:unit       # C++ unit tests (runs the Emscripten-built wasm/build/release/BespokeSynthWASM_test.js)
npm run test:e2e        # Playwright; needs a built dist/ including the WASM modules
```

Playwright projects: `chromium` (WebGL2, every spec), `chromium-webgpu` (WebGPU on SwiftShader Vulkan), `firefox` (WebGL2; run headed under `xvfb-run`) and `webkit` (WebGL2). `render-baselines.spec.ts` compares `?renderTest=1/2` against `tests/fixtures/render-baseline-*.png` and WebGPU against WebGL2; refresh with `UPDATE_RENDER_BASELINES=1` (see [docs/wasm/gpu-testing.md](docs/wasm/gpu-testing.md#pixel-baselines)).

Node's strip-only TypeScript mode rejects parameter properties and enums; declare fields explicitly. Browser storage is faked in `tests/unit/support/` (`fakeIndexedDb.ts`, `memoryHost.ts`, `fakeModule.ts`), so storage and session logic is unit-tested without a browser.

### TypeScript

```bash
npm run type-check      # Dry-run type checker (no emit)
npm run build:webpack   # ts-loader type-checks while bundling; no tsc emit
```

Configured in `tsconfig.json` with strict mode enabled. No implicit `any` types allowed.

## Debugging Tips

### Browser DevTools

1. Open DevTools (F12 in Chrome)
2. **Console** tab shows `console.log()` from both TypeScript and C++ code
3. **Sources** tab shows source maps for TypeScript (if `--mode development`)
4. **Performance** tab can profile rendering and audio callbacks

### WASM Debugging

C++ `console.log()` is available via Emscripten's `std::cout`:
```cpp
#include <iostream>
std::cout << "Debug message: " << value << std::endl;
```

Output appears in browser console.

### Common Issues

| Problem | Diagnosis |
|---------|-----------|
| "WebGPU not available" | Browser doesn't support WebGPU. Use Chrome 113+ or Edge. |
| Blank canvas | Check browser console for errors. Verify `bespoke_init()` returned 0 (success). |
| Silent audio | Audio may be muted by browser. Check volume in browser controls. |
| Shader compilation errors | Check `wasm/shaders/render2d.wgsl` for WGSL syntax errors. |
| Module load timeout | WASM download/parse took too long. Check network in DevTools. |

## References

- [Official Bespoke Synth Docs](https://www.bespokesynth.com/docs/)
- [Emscripten Documentation](https://emscripten.org/docs/)
- [WebGPU Specification](https://gpuweb.github.io/gpuweb/)
- [WGSL Spec](https://www.w3.org/TR/WGSL/)
- [SDL2 Audio](https://wiki.libsdl.org/SDL_OpenAudioDevice)
- [docs/wasm/README.md](docs/wasm/README.md) - Canonical WASM contributor guide
- [docs/DEVELOPER_CONTEXT.md](docs/DEVELOPER_CONTEXT.md) - Desktop architecture (for reference, not WASM)

## Build System Internals

### npm build script flow

```
npm run build
  ├─ build:wasm (cd wasm && ./build.sh)   # the only WASM compile
  │  ├─ emcmake cmake (build dir wasm/build/<flavor>)
  │  ├─ cmake --build --parallel <min(nproc, 8), or $BESPOKE_WASM_JOBS>
  │  └─ Replace wasm/dist/ with the new outputs
  └─ build:webpack (webpack --mode production)
     ├─ Load src/index.ts as entry
     ├─ Compile TypeScript via ts-loader (type errors fail the build)
     ├─ Copy wasm/dist → dist/wasm, src/audio/processors → dist/audio
     ├─ Apply HtmlWebpackPlugin
     └─ Output dist/bundle.[hash].js
```

### WASM build script flow

```
wasm/build.sh
  ├─ Source emsdk_env.sh (activate Emscripten)
  ├─ Check emcc >= .emscripten-version and the emdawnwebgpu port
  ├─ emcmake cmake wasm -B wasm/build/<release|debug|profile> \
  │  ├─ -DCMAKE_BUILD_TYPE=<Release|Debug|Profile>
  │  ├─ -DBESPOKE_WASM_BUILD_FLAVOR=<Release|Debug|Profile>
  │  └─ -DBESPOKE_WASM_LTO / _CLOSURE / _SIMD (env vars of the same name, all default ON)
  ├─ cmake --build --parallel <min(nproc, 8), or $BESPOKE_WASM_JOBS>
  └─ After a successful build, wipe and refill wasm/dist/:
     ├─ BespokeSynthWASM.html → index.html
     ├─ BespokeSynthWASM.js
     ├─ BespokeSynthWASM.wasm
     ├─ BespokeSynthWASM.data (preloaded resource pack, mounted at /resource)
     └─ BespokeSynthWASM_audio.js / .wasm (AudioWorklet engine)
```

### Output Structure After Build

```
dist/
├─ index.html             (from src/index.html via webpack)
├─ bundle.[hash].js       (compiled TypeScript)
├─ bundle.[hash].js.map   (source map, --mode development only)
├─ audio/                 (worklet processors from src/audio/processors)
└─ wasm/
   ├─ index.html          (from wasm/dist/, fallback shell)
   ├─ BespokeSynthWASM.js   (Emscripten runtime)
   ├─ BespokeSynthWASM.wasm (binary)
   ├─ BespokeSynthWASM.data (preloaded resource pack; the only copy that ships)
   └─ BespokeSynthWASM_audio.js / .wasm (AudioWorklet engine)
```
