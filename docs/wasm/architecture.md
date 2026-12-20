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
- `wasm/src/WasmBridge.cpp` is the C ABI and owns runtime initialization.
- `ModuleCanvas` owns the portable module graph and patch-state representation.
- `WasmModuleAdapter` (`wasm/include/BespokeWasm/WasmModuleAdapter.h`) is the per-module boundary between canvas UI, serialization, and `AudioGraphEngine` processing. `FilterModuleAdapter` is the first end-to-end adapter using `Source/BiquadFilter`.
- `Renderer2D` keeps WebGPU and WebGL2 drawing paths interchangeable. Both backends derive from `BatchedRenderer2D`, which owns all geometry (paths, text, quads) once: a backend only maps `BatchPipeline`s to its programs, uploads the frame's vertices into a buffer that grows to fit (up to `kMaxFrameVertices`; past it geometry is dropped and counted in `frameStats().droppedVertices`, never written past the GPU buffer) and issues the draws. Filled or stroked rounded rects and circles under an axis-aligned transform are one SDF quad (`fs_sdf_shape`), and the canvas grid is one quad (`drawDotGrid`, `fs_dot_grid`).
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
| `wasm/src/AudioGraphFeedback.cpp` | Feedback cables: a 128-frame ring per loop-closing cable, read into its delayed slot each piece |
| `wasm/src/AudioGraphLatency.cpp` | Latency compensation: delay rings for audio inputs that arrive ahead of a step's slowest input |

For desktop architecture, see [`docs/DEVELOPER_CONTEXT.md`](../DEVELOPER_CONTEXT.md). For WASM-specific decisions, this directory is canonical.
