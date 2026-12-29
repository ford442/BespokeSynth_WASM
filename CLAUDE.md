# CLAUDE.md

Guidance for coding agents (and people) working in this repository: the commands and the rules.
Reference detail lives in [`docs/wasm/`](docs/wasm/README.md).

## Two code paths

- **Desktop** (`Source/`): the full BespokeSynth on JUCE. Mostly not part of the web build.
- **Web** (`wasm/`, `src/`): the browser port (Emscripten, WebGPU with a WebGL2 fallback, AudioWorklet
  audio with SDL2 as a last resort). Its modules, UI, rendering and audio graph are its own. It does
  not host VST plugins.

The web build is **not fully independent** of `Source/`: `wasm/CMakeLists.txt` compiles a set of
desktop DSP and utility files (`CORE_SOURCES`, plus `BiquadFilter` and `Oscillator` in the worklet
engine and tests). A change to one of them changes both builds and must stay WASM-safe
([module-porting.md](docs/wasm/module-porting.md)).

| Directory | Contents |
|-----------|----------|
| `src/` | TypeScript shell: header, dialogs, patches, audio hosts, export |
| `wasm/src/`, `wasm/include/` | C++: bridge, canvas, renderers, audio graph and adapters |
| `wasm/shaders/` | WGSL (and the generated GLSL) |
| `wasm/types/` | TypeScript types of the WASM API |
| `wasm/tests/`, `tests/` | C++ unit tests; Node unit tests and Playwright |
| `dist/`, `wasm/dist/` | Build output (not committed) |

## Commands

Node 22.15+. WASM builds need the Emscripten version in `.emscripten-version` (currently 6.0.12),
activated with `source emsdk_env.sh`; see [build.md](docs/wasm/build.md).

```bash
npm install
npm run build              # WASM + TypeScript + webpack -> dist/
npm run build:wasm         # WASM only (cd wasm && ./build.sh)
npm run build:web-only     # web bundle only, no WASM
npm run dev                # dev server, http://localhost:8080
npm run serve              # serve dist/ on port 8000 with COOP/COEP
npm run lint
npm run type-check
npm run type-check:tests
npm run clean              # remove build outputs (clean:all also removes node_modules)
```

```bash
npm run test:unit:js       # Node unit tests
npm run test:unit          # C++ unit tests (needs the WASM build)
npm run test:e2e           # Playwright (needs a built dist/ with the WASM modules)
npm run test:exports       # exports.txt, KEEPALIVE symbols and the .d.ts agree
npm run test:size          # gzipped .wasm against wasm/size-budget.json
npm run test:glsl          # generated GLSL is current
```

Playwright projects: `chromium` (WebGL2, every spec), `chromium-webgpu` (SwiftShader Vulkan),
`firefox` (headed, under `xvfb-run`) and `webkit`. `render-baselines.spec.ts` compares
`?renderTest=1/2/3/4` against `tests/fixtures/render-baseline-*.png`; refresh with
`UPDATE_RENDER_BASELINES=1` ([gpu-testing.md](docs/wasm/gpu-testing.md#pixel-baselines)).

## Rules

### Audio

- No allocation or blocking in the engine block: `new`/`delete` and `RtMutex` locks inside an
  `AudioRtScope` abort in unit tests. Use `RtMutex` for any mutex the UI shares with audio state.
  Engine state is sized on the UI thread after a publish (`prepareRuntimeStates`).
- Control changes take the fast path (`ParamChange`); only topology changes republish. Adapter
  params are `constexpr ParamDescriptor` tables: add a row, keep ids stable.
- No voice starts, stops or is stolen in one sample (`test_voice_clicks`).
- Params holding pointers are rebound in `WasmModuleAdapter::rebindParams`. New resources are
  reported from `collectResources`.
- A note processor passes note ids and Expression events on.
- An offline render uses `prepareSnapshotForOffline` and `setLiveInput(false)`: it must not touch
  what is playing.
- Moving many controls over time is the engine's job (`AudioGraphScenes.cpp`), never a stream of
  `ParamChange`s. A control that starts something (Record, Clear) is flagged `kParamCommand`, so
  snapshots leave it alone.
- Notes are data, not params: a module that plays notes holds an immutable `NoteClip`, and an edit goes
  through `ModuleCanvas::setModuleNoteClip`, which compiles no plan. Every note-on gets its note-off
  (`test_note_clip`, `test_note_clip_graph`). The engine only reports what it records (`ClipCapture.h`);
  the UI thread builds the clip (`test_clip_record`).
- The piano roll (`PianoRoll*.cpp`) previews a drag and writes it once, on release. A note heard from it is
  a preview: played through the clip only by the live engine, never recorded or rendered.
- A control that is never saved or undone (Record) is flagged `kParamTransient`; use `savedControlMap`
  for anything that is kept.
- Don't infer "audio works" from a backend having started: ask `src/audio/audioStatus.ts`.
- Signal taps (`SignalTaps.h`) are read-only and cost nothing unwatched: capture goes through
  `captureSignal*`, never allocates, and never changes a sample (`test_signal_taps`). Only outputs
  with a cable on screen are watched. A module that has a cycle to show implements `tapPhase`.

### Canvas, patches and UI

- New canvas edits go through `createModule` / `deleteModule` / `connectModules` /
  `setModuleControlValue` (or record a command) so they can be undone.
- Hit tests and drawing share geometry (`zOrder()`, `CableCurve`, `Module::portWorldX/Y`,
  `Module::controlRect`, `SliderPanelModule` cells); keep them shared.
- Every control module is a `SliderPanelModule`; rows and widgets come from its specs and
  `ParamDescriptor::widget`. A display goes in `renderHeaderArea`; don't draw control rows by hand.
  Colours come from `UITheme` (the active theme), sizes from its type and spacing scales; a new
  themed colour is a `ThemeColorId` slot with a row in every preset.
- Demos are laid out by `scripts/gen_demos.py` from real panel sizes; after a panel changes size,
  re-record `panels.json` and run it ([live-instrument.md](docs/wasm/live-instrument.md#demo-gallery)).
- Live drawing (cables, modulation marks, playheads) happens only while the transport plays and
  Cable activity is not Off: a stopped patch draws plain cables and asks for no frames.
- A new module has a description and a tooltip per control (`scripts/bake_module_help.py --check`).
- Every way of replacing the patch goes through `PatchSessionController`; don't call
  `bespoke_load_state_json` from UI code. Save and auto-save write only to `session.id`.
- There are no C++ exceptions, so anything a user can hand the app as a file is a fuzz input: load
  paths end in `ModuleCanvas::applyStateSnapshot`, which clamps against the descriptors.
- IndexedDB promises resolve on the transaction's `oncomplete`. Shutdown is on `pagehide`.
- No `eval` / `Function` on the main thread; user scripts run in the sandboxed worker.
- The header stays one row at every width, with Play/Stop, Rec, the patch name, undo/redo and audio
  status always visible. Patch and file commands go in **File**, preferences in **Settings**
  (developer ones under *Advanced*). Menus and dialogs come from `src/ui/popups.ts` (keyboard,
  Escape, focus return); targets are at least 44 px. `tests/e2e/header.spec.ts` checks it.
- Everything on the canvas must stay reachable without a pointer: controls come from
  `ParamDescriptor`s into `src/ui/paramOutline.ts`, step patterns from `Module::stepRows()`. `tests/e2e/accessibility.spec.ts` runs axe.
- Never hard-code a renderer name in HTML; `updateRendererStatus` fills it in.

### Build and code

- `CanvasHost.resize()` owns canvas sizing and passes the exact backing size to C++; see
  [gpu-context.md](docs/wasm/gpu-context.md#hidpi--devicepixelratio). WebGPU shaders return through
  `present()` or `present_vivid()`; wait for pending pipelines before reading pixels.
- Use the derivative helpers in `render2d.wgsl` for shader edges and batch cables through
  `WidgetPainter::drawCables`; see [gpu-testing.md](docs/wasm/gpu-testing.md#anti-aliasing).
- Pass strings to C with `withCStrings` (`stringToNewUTF8` + `_free`), allocate with `wasmMalloc`,
  and read heap views after any call that can grow the heap. Only `HEAP8`, `HEAPF32` and `HEAPU8`
  are exported.
- A new export goes in `wasm/exports.txt` (or `exports_audio.txt`) and the `.d.ts`; call
  `module._bespoke_*()` directly.
- Shaders are WGSL. After editing `render2d.wgsl`, run `npm run gen:glsl` and commit
  `wasm/shaders/glsl/`. Don't hand-write GLSL.
- TypeScript is strict. Node's strip-only mode (unit tests) rejects parameter properties and enums.
  `no-unnecessary-condition` and `no-floating-promises` are errors.
- C++ follows `.clang-format` (3-space indent; `PascalCase` types, `camelCase` methods, `mMember`,
  `kConstant`, `bespoke_snake_case` for the C API).
- A raised WASM size allowance is recorded in [module-porting.md](docs/wasm/module-porting.md).
- A test that reloads and expects a fresh patch uses `gotoApp(page, 'recover=0')`.

## Where to read more

| Topic | Document |
|-------|----------|
| Layers, init sequence, C API, file layout | [architecture.md](docs/wasm/architecture.md) |
| Toolchain, build flow, output layout | [build.md](docs/wasm/build.md) |
| Renderers, audio threading, heap, patches, debugging | [runtime-notes.md](docs/wasm/runtime-notes.md) |
| Header, export, accessibility | [app-shell.md](docs/wasm/app-shell.md) |
| Audio graph | [audio.md](docs/wasm/audio.md), [wasm-audio.md](docs/wasm-audio.md) |
| MIDI, QWERTY, MPE, undo, canvas editing, live cables, snapshots, performance view | [live-instrument.md](docs/wasm/live-instrument.md) |
| Sessions, recovery, share links | [patches-and-sessions.md](docs/wasm/patches-and-sessions.md) |
| Samples, recording | [samples.md](docs/wasm/samples.md) |
| Adding modules | [module-porting.md](docs/wasm/module-porting.md) |
| Hosting | [DEPLOYMENT_GUIDE.md](docs/DEPLOYMENT_GUIDE.md) |
