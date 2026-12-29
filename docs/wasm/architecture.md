# WASM architecture

The browser port owns its own runtime and supports a deliberately smaller module set than desktop.

```mermaid
flowchart LR
  TS[TypeScript: src/index.ts] <--> Bridge[WasmBridge C API]
  Bridge --> Canvas[ModuleCanvas and graph state]
  Canvas --> Renderer[Renderer2D]
  Renderer --> GPU[WebGPU]
  Renderer --> GL[WebGL2 fallback]
  Bridge --> Audio[SDL2 / WASM audio callback]
  Audio --> Graph[AudioGraphEngine]
  Graph --> Analysis[Audio analysis ring]
  TS --> Bridge
```

- `src/index.ts` loads the Emscripten module, selects a renderer, and forwards browser input.
- `wasm/src/WasmBridge*.cpp` is the C ABI, one file per area; `WasmBridgeInit.cpp` owns runtime initialization.
- `ModuleCanvas` owns the portable module graph and patch-state representation.
- `WasmModuleAdapter` (`wasm/include/BespokeWasm/WasmModuleAdapter.h`) is the per-module boundary between canvas UI, serialization, and `AudioGraphEngine` processing. `FilterModuleAdapter` is the first end-to-end adapter using `Source/BiquadFilter`.
- `Renderer2D` keeps WebGPU and WebGL2 drawing paths interchangeable. Both backends derive from `BatchedRenderer2D`, which owns all geometry (paths, text, quads) once: a backend only maps `BatchPipeline`s to its programs, uploads the frame's instances and vertices into buffers that grow to fit (up to `kMaxQuads`, `kMaxCableSegments` and `kMaxTriangleVertices`; past them geometry is dropped and counted in `frameStats().dropped`, never written past the GPU buffer) and issues the draws. Rects, rounded rects, circles, strokes, sliders and glyphs share one quad pipeline and the other widgets a second, so a whole patch takes a few dozen draws ([gpu-testing.md](gpu-testing.md#draw-calls)); the canvas grid is one quad (`drawDotGrid`, `fs_dot_grid`).
- `AudioGraphEngine` processes the supported graph subset; do not assume desktop audio modules are present.

## Module canvas file layout

| File | Responsibility |
|------|----------------|
| `wasm/include/BespokeWasm/ModuleCanvas.h` | Canvas API, patch snapshots |
| `wasm/include/BespokeWasm/AudioGraphTypes.h` | Lock-free audio graph POD types |
| `wasm/include/BespokeWasm/WasmModuleAdapter.h` | Adapter interface + registry (DSP only) |
| `wasm/include/BespokeWasm/adapters/FilterModuleAdapter.h` | Filter adapter (DSP + metadata) |
| `wasm/include/BespokeWasm/PortTypes.h` | Port types, audio roles, categories (shared by DSP and canvas) |
| `wasm/include/BespokeWasm/modules/WasmModules.h` | Concrete canvas module classes |
| `wasm/src/ModuleCanvas.cpp` | CRUD, graph snapshot publish, state apply |
| `wasm/src/ModuleCanvasRender.cpp` | Canvas rendering: z-ordered modules, culling (`lastRenderStats`), selection overlay |
| `wasm/src/ModuleCanvasInput.cpp` | Mouse/keyboard interaction |
| `wasm/src/ModuleCanvasEdit.cpp` | Selection, z-order, clipboard (patch JSON), context menu, rename / comment text, zoom to fit, find |
| `wasm/src/ModuleCanvasScenes.cpp` | Snapshots modules: capture, recall, slot edits, publishing slots to the engine |
| `wasm/src/ModuleCanvasPerformance.cpp` | Pinned controls and the canvas lock of the performance view |
| `wasm/src/ModuleCanvasSpawnMenu.cpp` | Spawn menu and its "find module" mode (scrolling, search) |
| `wasm/src/ModuleCanvasHelpers.cpp` | Shared text/layout helpers |
| `wasm/src/Module.cpp` | Base `Module` UI chrome |
| `wasm/src/modules/*.cpp` | Per-type canvas UI implementations |
| `wasm/src/WasmModuleAdapterRegistry.cpp` | Built-in adapter registration |
| `wasm/src/ModuleFactory.cpp` | Canvas UI per type: `UiModuleFactories.cpp` entries, else the generated panel |
| `wasm/src/UiModuleFactories.cpp` | Which canvas class (or slider rows) shows each built-in type |
| `wasm/resource-pack/` | Minimal Emscripten preload set (see [resources.md](resources.md)) |

## Audio engine file layout

`AudioGraphEngine` is one class; its implementation is split by job (`wasm/src/AudioGraphEngineInternal.h` holds the scratch and the per-piece context they share):

| File | Responsibility |
|------|----------------|
| `wasm/src/AudioProcessPlan.cpp` | Compiles a snapshot into a plan: topological order, buffer slots, event-source order |
| `wasm/src/AudioGraphEngine.cpp` | Lifecycle, runtime state slots (`prepareRuntimeStates`), stats |
| `wasm/src/AudioGraphEngineParams.cpp` | Live params: snapshot adoption, the param queue, smoothers |
| `wasm/src/AudioGraphScheduler.cpp` | `processBlock`: note ring, timed notes, stopped-transport folding, splitting a block into pieces on the 128-frame control grid |
| `wasm/src/AudioGraphEvents.cpp` | Pulse and note emitters and processors, event merging, MIDI out |
| `wasm/src/AudioGraphNodes.cpp` | One piece: modulation and audio steps in plan order, host output |
| `wasm/src/AudioGraphModulation.cpp` | Modulation cables onto controls: per-piece params, audio-rate signals, held values |
| `wasm/src/AudioGraphScenes.cpp` | Snapshots: recalls on their beat, morphs on the control grid, the XY pad |
| `wasm/src/AudioGraphFeedback.cpp` | Feedback cables: a 128-frame ring per loop-closing cable, read into its delayed slot each piece |
| `wasm/src/AudioGraphLatency.cpp` | Latency compensation: delay rings for audio inputs that arrive ahead of a step's slowest input |

## Layers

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

## Initialization sequence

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

## C API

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
void bespoke_resize(int width, int height);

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

The TypeScript module loads WASM functions via the Emscripten Module object:

```typescript
// Access WASM functions from TypeScript
const Module = await loadWasmModule(canvas);

// Call exported C functions
const initResult = Module._bespoke_init(width, height, sampleRate, bufferSize);
Module._bespoke_render();
Module._bespoke_mouse_down(x, y, button);
```

## Key implementation files

### TypeScript/Web (`src/`)

- **`index.ts`** - Main entry point, WASM loader, BespokeSynthApp class
- **`index.html`** - HTML template (minimal, mostly generated by webpack)
- **`styles.css`** - Global styles and layout

### WASM Bridge & Core (`wasm/src/`)

- **`WasmBridge{Init,Render,Audio,Patch,Input,Live,Performance}.cpp`** - C API implementation (exported functions)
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
  - `vs_quad`/`fs_quad`: rects, shapes, strokes, sliders and SDF text; `fs_widget`: the other widgets
  - `vs_*_fetch`: the same quads and cables read from a storage buffer (WebGPU)
  - Cables (`fs_cable_glow`, `fs_cable_core`), dot grid, polygon fills, 5x7 pixel text (`fs_pixel_text`)
  - Live scope/spectrum (`fs_live_waveform`, `fs_live_spectrum`) reading GPU buffers
- **`analyzer_fft.wgsl`** - Compute FFT for the docked analyzer (WebGPU only; WebGL2 uses `AudioAnalysis::computeSpectrum`)
- **`glsl/`** - GLSL ES 3.00 generated from `render2d.wgsl` for WebGL2 (`npm run gen:glsl`; do not edit)

For desktop architecture, see [`docs/DEVELOPER_CONTEXT.md`](../DEVELOPER_CONTEXT.md). For WASM-specific decisions, this directory is canonical.
