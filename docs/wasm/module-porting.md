# ADR: WASM Module Porting Strategy

**Status:** Accepted

**Decision:** Use incremental ports backed by a WASM module adapter layer. The adapter owns the browser UI and graph ports while reusing desktop DSP kernels only when their dependency closure is WASM-safe. Do not compile desktop `IDrawableModule` subclasses into the browser target as the default path.

## Context

The desktop factory in `Source/ModuleFactory.cpp` registers a broad desktop catalog. `Source/CMakeLists.txt` enumerates 369 C++ implementation files, including the module factory, UI controls, save/load, hardware integrations, and plug-in hosting. The WASM canvas currently has a small native module hierarchy and cannot safely claim desktop module parity.

The important distinction is oscillator support:

| Surface | Current state | Dependency result |
| --- | --- | --- |
| `Source/Oscillator.cpp` | Already in `wasm/CMakeLists.txt` `CORE_SOURCES` | Compiles as reusable DSP kernel |
| `Source/SingleOscillator.cpp` | Desktop visual/instrument module | Blocked by `IDrawableModule`, controls, note/polyphony plumbing, OpenFrameworks, NanoVG, and desktop save UI |
| WASM `OscillatorModule` | Native canvas module | Uses a limited local oscillator implementation and graph contract |

Directly adding `ModuleFactory.cpp` would pull every registered module header into the compilation closure. That is not a minimum compile set and would turn feature delivery into a platform-port of the desktop UI framework.

## Decision

Create `WasmModuleAdapter` as the future boundary between `ModuleCanvas::Module` and desktop-derived DSP components.

```text
ModuleCanvas port/control state
        |
WasmModuleAdapter (WASM UI, serialization, graph contract)
        |
WASM-safe DSP kernel from Source/ or a compatible implementation
        |
AudioGraphEngine::processBlock()
```

Adapters must expose typed input/output ports, controls, block processing, and a serializable state map. They must not depend on `IDrawableModule`, NanoVG, OpenFrameworks drawing, VST, MIDI hardware, or desktop-global UI state.

Initial priority order:

1. Oscillator: replace the local waveform implementation with the existing `Oscillator` DSP kernel where behavior matches.
2. Filter: retain/reuse `BiquadFilter` with adapter-owned cutoff and resonance controls.
3. Gain and output: keep lightweight WASM adapters; no desktop UI reuse is required.
4. Sequencer: define note/pulse block events before choosing a desktop DSP subset.
5. Sampler: defer until browser asset loading, decode, memory limits, and persistence semantics are defined.

## Alternatives Considered

### A. Incremental adapter ports

Accepted. It makes parity explicit per module, bounds each dependency closure, and preserves the WASM renderer and graph as the browser authority.

### B. Shared header-only audio abstraction

Deferred. Extracting `IAudioSource`/`IAudioReceiver` may become useful after three adapters demonstrate common duplication. Doing it first risks moving desktop global assumptions into a nominally shared API.

### C. Permanently decoupled hierarchy

Rejected as the long-term direction. It permits fast demos but makes behavioral parity, patch compatibility, and maintenance progressively more expensive.

## Dependency Audit

| Category | Examples | Primary blockers | Port rule |
| --- | --- | --- | --- |
| DSP effects/sources | `Oscillator`, `BiquadFilter`, `ADSR`, `LFO` | `SynthGlobals`, OpenFrameworks math helpers | Reuse after a narrow WASM compatibility audit |
| Drawable audio modules | `SingleOscillator`, effect modules | `IDrawableModule`, sliders, dropdowns, NanoVG, JSON UI/save state | Rebuild UI as an adapter; do not compile desktop drawable class |
| Note/pulse sequencers | `StepSequencer`, `NoteStepSequencer` | note buffers, timing globals, UI grids, persistence | Define WASM event graph and port one behavior at a time |
| Sample/file modules | `Sampler`, `SamplerGrid` | filesystem, decode, waveform UI, memory use | Browser asset/persistence design required first |
| Integrations | VST, MIDI controllers, hardware modules | native APIs, device access, plugin hosting | Out of scope for the WASM parity roadmap |

## Prototype Result

The DSP oscillator prototype already succeeds: `Source/Oscillator.cpp` is compiled by the WASM target. The desktop `SingleOscillator` prototype is intentionally not added because its header directly includes `IAudioSource`, `PolyphonyMgr`, `INoteReceiver`, `IDrawableModule`, `Slider`, `DropdownList`, `ADSRDisplay`, `Checkbox`, `RadioButton`, and `IControlVisualizer`. This validates the adapter decision without introducing a misleading partial desktop build.

## Size Budget and Measurement

The current optimized artifact is approximately 1.4 MB (`wasm/dist/BespokeSynthWASM.wasm`). Before every group of ten adapters, record a baseline and post-build size:

```bash
stat -c '%s' wasm/dist/BespokeSynthWASM.wasm
npm run build:wasm
stat -c '%s' wasm/dist/BespokeSynthWASM.wasm
```

Report absolute bytes, delta bytes, and the retained module list in the PR. The initial planning budget is **+250 KB compressed-equivalent per ten DSP-only adapters**; sampler, FFT, and asset-heavy modules require separate budgets. No extrapolated estimate is recorded before the first ten-adapter measurement.

## Consequences

- `ModuleCanvas` remains the source of truth for WASM interaction and serialization.
- Desktop module names may be reused only when the adapter documents supported controls and port semantics.
- Unknown desktop module types load as explicit placeholders, not as a different DSP behavior (implemented in wave 3: [wasm/audio.md](audio.md#unknown-module-types)). Never alias an unknown name onto `oscillator` or any other adapter.
- A new module must include a graph/audio test and a saved-state compatibility fixture before it is marked ported.

## Implementation status (2026-08)

The adapter boundary is implemented in code:

- `WasmModuleAdapter` + `WasmModuleAdapterRegistry` register module metadata, typed parameter blocks, ports, and DSP. Adapters are DSP only: the canvas UI of a type comes from `ModuleFactory` (UI module only), see [DSP and UI](#dsp-and-ui).
- **Filter** is the first adapter with end-to-end `processAudio` using `Source/BiquadFilter` (`FilterModuleAdapter`).
- **ADSR**, **Delay**, **Noise**, **Oscillator**, **Gain**, **LFO**, **Output**, **Transport**, and **Scale** are first-class adapters (no `SimpleWasmModuleAdapter` lambda pile).
- **Step Sequencer** (`stepsequencer`) is the first `NoteSource` adapter: transport-synced 16-step grid, Note out → instrument Pitch, pattern/pitch/gate/steps in patch JSON. Desktop sequencers are reference-only (not compiled into WASM).
- **Reverb** is the first module added under the self-registration rule: one header, one source, one CMake line (`BESPOKE_REGISTER_MODULE` + `BESPOKE_WASM_ADAPTER_SOURCES`).
- `AudioGraphEngine` walks the compiled process plan and calls `adapter->processAudio(...)`. Module parameters live in adapter-defined PODs in a snapshot param arena; runtime state is an adapter-sized arena, not a struct-of-everything.

### How to add a module

1. Add `wasm/include/BespokeWasm/adapters/FooModuleAdapter.h` with a POD `FooParams`, an optional runtime-state struct, and `FooModuleAdapter : AdapterStorage<FooParams, FooState>` (sizes, construction and destruction come from the base).
2. Add `wasm/src/adapters/FooModuleAdapter.cpp` implementing:
   - `typeId`, `displayName`, `category`, `audioRole`
   - `paramTable()`: a `constexpr ParamDescriptor` table, one row per control (`.id` = row index, `.offset = offsetof(FooParams, field)`, `.smoothingMs = kParamSmoothingMs` for level-like controls). Append rows; never reorder, since ids are the wire format of control changes.
   - `inputPorts` / `outputPorts` as `constexpr PortDescriptor` tables (with `PortChannels` when a port needs mono or stereo)
   - `bindParams` / `rebindParams` / `collectResources` only if params point at store memory (samples, arenas)
   - `stopRuntimeState` for a note module that keeps state over a stop; return true only if it still ends the notes it has sounding ([audio.md](audio.md#note-processors))
   - `processAudio` when the module owns DSP (no allocation; see the RT guard in `AudioRtGuard.h`)
   - `BESPOKE_REGISTER_MODULE(FooModuleAdapter);`
3. Add one line to `BESPOKE_WASM_ADAPTER_SOURCES` in `wasm/CMakeLists.txt`.
   Only if the generated panel is not enough: a row in `wasm/src/UiModuleFactories.cpp` (and the canvas class under `wasm/src/modules/`, listed in `BESPOKE_WASM_UI_SOURCES`).
4. Add graph and/or adapter unit tests in `wasm/tests/` (pick the matching `test_*.cpp`, declare in `test_common.h`, call from `test_main.cpp`).
5. Saved patches stay control-name JSON; bump `kPatchSchemaVersion` only when the on-disk map changes, and extend `migratePatchState()`.

For a flat list of ranged controls, write no UI at all: give each `ParamDescriptor` its presentation (`.label`, `.display` (`ParamDisplay::Percent`, `Hertz`, `Choice`, ..., `Hidden`), `.choices`, `.logarithmic`, `.widget`) and add no UI factory; `ModuleFactory` builds the panel with `slidersFromParams(paramTable())` (`createGeneratedPanel`; `Bitcrush` is the example). MIDI learn takes its range from the same descriptor (`ModuleCanvas::controlRangeFor`), so a learned CC reaches the whole range. `slidersFromParams(adapter.paramTable(), { ... })` in `UiModuleFactories.cpp` still picks and orders rows by hand where a type wants that. Multi-port audio, multi-output notes and pulse processors are covered in [wasm/audio.md](audio.md#per-port-routing); note processors (`WasmAudioRole::NoteProcessor`, `processNotes`) in [wasm/audio.md](audio.md#note-processors).

### DSP and UI

An adapter is the DSP of a type: `paramTable()`, ports, the POD params, runtime state, `processAudio` / `processNotes` / the emitters. It includes no canvas header and never creates a `Module`. The canvas side is separate:

- `ModuleFactory::createModule(type, id)` (UI module only) looks the type up in `builtInUiFactories()` (`wasm/src/UiModuleFactories.cpp`: a custom canvas class, or a `SliderPanelModule` with hand-picked rows) and otherwise builds the panel generated from the descriptors. `ModuleFactory::registerUi` replaces one at run time (tests).
- CMake builds two object libraries: `bespoke_dsp` (engine, plan, codec, params, sample and looper stores, every adapter) and `bespoke_ui` (`Module`, the canvas, panels and per-type canvas classes, patch JSON, fonts, `WidgetPainter`, `BatchedRenderer2D`). The app links both plus the bridge and renderers; the AudioWorklet engine links `bespoke_dsp` and `AudioWorkletEngine.cpp` only; the unit tests link both. Object libraries rather than static archives, because adapters register from static initializers.
- Shared enums (`PortType`, `WasmAudioRole`, `ModuleCategory`) live in `PortTypes.h`; `ModuleTypes.h` adds the canvas `Port` and `Connection`.

**Widgets.** `ParamDescriptor::widget` (`ParamWidget`) says what a control is drawn as in a `SliderPanelModule`, generated or listed:

| Widget | Drawn as | The pointer |
| --- | --- | --- |
| `Auto` | A `Toggle` for a two-way `Bool`, a `Selector` for a control with choices, else a `Slider` | |
| `Slider` | The label on the left and the value on the right, above a thin track | sets the value under it |
| `Knob` | A knob with its label and value below; a run of knobs fills a grid, as many columns as fit at 44 px | drags up and down, the whole range in 120 px; a click alone changes nothing |
| `Toggle` | A row with "On" / "Off" beside a switch | flips it on a click |
| `Selector` | As a slider, the track cut into one segment per whole value | takes the segment under it |
| `XY` | A pad over this control (across) and the next one in the list (up) | sets both |

`SliderPanelModule::layoutCells` places the widgets in `Cell`s; drawing, `controlNameAt`, `controlRect` and `controlKnob` all read those cells, so a hit lands on what is drawn (`test_panel_widgets`). A subclass that swaps `mSpecs` calls `layoutCells()` again. Compressor, chorus, distortion and waveshaper use knobs and the panner an XY pad.

No text is drawn over a fill or a thumb. A panel with more than 12 rows has two columns (a spec's `newColumn` says where the second starts). `rowShown` leaves out a row that does nothing now (the oscillator's `detune` with one voice). `controlTrack` is the part of a row the value runs along, which is where modulation marks go.

**Every control module is a `SliderPanelModule`** (Comment and Script are text). A module with a display (waveform, curve, step grid, meters) passes a header height and draws in `renderHeaderArea`; a control shown there and not in a row answers `controlNameAt` and `headerControlRect`. `test_panel_widgets` checks, for every type, that `controlRect` is the drawn row and that a modulation mark stays inside it.

**Shape editors.** Some panels edit their display directly, through `handleMouseDown` / `handleMouseDrag`, so a drag is one undo step like any control gesture:

- **Filter**: the response over 20 Hz to 20 kHz (`FilterModule::curveRect`), with one point (`curvePoint`): across is the cutoff by ratio, up the resonance. Only the point is grabbed; the rest of the curve is still the `cutoff` control for a plain drag, MIDI learn and modulation cables.
- **ADSR**: the envelope (`AdsrModule::graphRect`, `graphPoints`) with three handles: attack; decay across and sustain up; release. Each stretch of the envelope answers `controlNameAt` with the control that shapes it. While playing, a dot shows the envelope's position.

- **EQ**: a point per band on the response curve (`EqModule::bandPoint`): across is its frequency, up its gain.
- **Sampler**: the start and end markers are dragged in the top half of the waveform, the loop's in the bottom half (`SamplerModule::markerHandle`).

**Size record (#148, DSP/UI split).** Release (`-O3`, LTO, closure, SIMD) `wasm/dist`, gzip -9, same tree before and after:

| Artifact | Before: raw | Before: gzip | After: raw | After: gzip | Delta gzip |
| --- | --- | --- | --- | --- | --- |
| `BespokeSynthWASM_audio.wasm` | 639,028 | 248,527 | 441,036 | 168,476 | **−80,051** (−78.2 KiB, −32%) |
| `BespokeSynthWASM.wasm` | 1,326,011 | 492,955 | 1,322,946 | 490,679 | −2,276 |

The worklet engine no longer links `Module.cpp`, the 16 module canvas classes, `SliderPanelModule` / `SamplePanelModule`, the note-sequencer grid, `PixelFont`, `SdfFont`, `WidgetPainter` or `ModuleCanvasHelpers`.

**Size record (#148, the rest of signal engine v2).** Same build, from the split above to the end of the issue (per-parameter modulation and its canvas UI, sample-accurate events, feedback cables, per-sample ramps, latency compensation, PolyBLEP, oversampling in three adapters, per-module runtime state, chunked sample transfer):

| Artifact | After the split: gzip | Now: raw | Now: gzip | Delta gzip |
| --- | --- | --- | --- | --- |
| `BespokeSynthWASM.wasm` | 490,679 | 1,413,521 | 517,636 | +26,957 (+26.3 KiB) |
| `BespokeSynthWASM_audio.wasm` | 168,476 | 497,142 | 182,938 | +14,462 (+14.1 KiB) |

No allowance was raised: `npm run test:size` reports 684.8 KiB of the 1058.7 KiB budget.

**Size record (#159, per-note expression).** Same build, before and after the issue (note ids and expression through the engine, processors and five synths, `pressuretocv`, `slidetocv`, the expression cells on the oscillator and sampler panels):

| Artifact | Before: gzip | Now: raw | Now: gzip | Delta gzip |
| --- | --- | --- | --- | --- |
| `BespokeSynthWASM.wasm` | 530,013 | 1,525,624 | 546,256 | +16,243 (+15.9 KiB) |
| `BespokeSynthWASM_audio.wasm` | 183,891 | 530,528 | 198,026 | +14,135 (+13.8 KiB) |

No allowance was raised: `npm run test:size` reports 726.5 KiB of the 1058.7 KiB budget.

**Size record (catalog wave 5).** Same build, before and after 23 adapters (seven sequencers, six note effects, four audio modules, six visualizers), their panels, module taps, desktop import and help ([audio.md](audio.md#catalog-wave-5-sequencers-note-fx-audio-visualizers)):

| Artifact | Before: raw | After: raw | After: gzip | Delta gzip |
| --- | --- | --- | --- | --- |
| `BespokeSynthWASM.wasm` | 1,525,624 | 1,672,979 | 582.7 KiB | about +49 KiB |
| `BespokeSynthWASM_audio.wasm` | 530,528 | 641,089 | 225.3 KiB | about +32 KiB |

No allowance was raised: `npm run test:size` reports 808.1 KiB of the 1058.7 KiB budget.

**Size record (#170, sharper rendering and link options).** Release (LTO, closure, SIMD) on Emscripten 6.0.12, gzip -9 in bytes. The tree before this change was 612,745 (UI `.wasm`) and 24,384 (UI `.js`); its own code added 2,568 and 997. Each row relinks that code with one change:

| Change | UI `.wasm` | UI `.js` | Kept |
| --- | ---: | ---: | --- |
| none | 615,313 | 25,381 | |
| `-sMALLOC=emmalloc` | −3,116 | 0 | yes, UI module only: the engine module takes samples on the audio thread and keeps dlmalloc |
| `-sEVAL_CTORS=1` | −542 | +2 | yes |
| `-sTEXTDECODER=2` | 0 | −159 | yes, UI module only: an AudioWorklet has no `TextDecoder` |
| `-sGL_TRACK_ERRORS=0` | 0 | −230 | yes |
| `-sGL_SUPPORT_AUTOMATIC_ENABLE_EXTENSIONS=0` | 0 | −203 | yes, with `enableExtensionsByDefault = EM_FALSE` |
| `-sGL_ENABLE_GET_PROC_ADDRESS=0` | 0 | +1 | no: closure already removes it |
| trimmed `INCOMING_MODULE_JS_API` | 0 | −377 | yes; a new factory option must be added to the list |
| `-Os` for `bespoke_ui` (`BESPOKE_WASM_UI_OS`) | **−30,966** | 0 | yes; DSP, renderers and bridge stay `-O3` |
| all kept | **581,934** | **24,484** | |

`npm run test:size` reports 803.5 KiB of the 1058.7 KiB budget (833.5 before). Drawing costs the same: p95 frame time in `perf-e2e.json` is 0.65 to 0.74 ms against 0.67 to 0.73 ms before. `-mrelaxed-simd` and `-ffast-math` are not used: a patch must render bit-identically everywhere. The render-test scenes cost 2,288 bytes gzip (0.4 % of the UI module) and stay in release builds, which are what CI's browser tests run; `-DBESPOKE_WASM_RENDER_TESTS=OFF` leaves them out.

**Size record (#173, snapshots, morphs, macros and the performance view).** Same build. The two modules, the engine's scene code (in both `.wasm` files), the slot and pin edits and eleven exports took `npm run test:size` from 838.6 to 881.7 KiB of the 1058.7 KiB budget. No allowance was raised.

**Size record (#174, note clips).** Same build. The clip data, its text form, the `noteclip` player and panel, and the clip-only publish added 41.8 KB to the UI `.wasm` and 27.5 KB to the engine `.wasm` (uncompressed). `npm run test:size` reports 906.0 KiB of the 1058.7 KiB budget. No allowance was raised.

**Size record (#187, writing melodies).** Same build. `npm run test:size` reports 955.8 KiB of the 1058.7 KiB budget: 926.5 with MIDI import and recording into clips, the rest is the piano roll (view, input and drawing, about 27 KiB compressed in the UI module) and the step rows of the outline. No allowance was raised.

### Catalog wave 2 size record (2026-09)

Measured Release (`-O3`, LTO, SIMD) `wasm/dist/BespokeSynthWASM.wasm`, gzip -9 as the compressed-equivalent:

| Build | Raw bytes | gzip bytes |
| --- | --- | --- |
| Before wave 2 | 839,874 | 305,673 |
| After wave 2 | 857,158 | 315,988 |
| **Delta** | **+17,284** | **+10,315** |

Leave-one-out line items (raw / gzip). LTO makes these non-additive:

| Item | Raw | gzip |
| --- | --- | --- |
| `drumseq` (adapter + grid UI) | +6,245 | +1,940 |
| `compressor` | +2,700 | +898 |
| Freeverb in place of the Schroeder reverb | +2,764 | +810 |
| `waveshaper` | +2,052 | +896 |
| `mixer` | +1,799 | +703 |
| `chorus` | +1,575 | +721 |
| `clockdivider` | +997 | +400 |

Retained modules: oscillator, noise, sampler, filter, gain, delay, adsr, lfo, reverb (freeverb), looper, stepsequencer, pulsetonote, transport, scale, output, **mixer, compressor, chorus, waveshaper, clockdivider, drumseq**. That is well inside the +250 KB compressed per ten DSP adapters budget.

### Catalog wave 3 size record (2026-10)

Measured Release (`-O3`, SIMD, **LTO off**) `BespokeSynthWASM.wasm` and `.data`, gzip -9 as the compressed-equivalent. The baseline is an LTO-off build of the tree just before the wave (the wave-2 table above is an LTO build, so the two tables do not chain):

| Artifact | Before: raw | Before: gzip | After: raw | After: gzip | Delta raw | Delta gzip |
| --- | --- | --- | --- | --- | --- | --- |
| `BespokeSynthWASM.wasm` | 1,344,460 | 478,006 | 1,385,212 | 493,296 | **+40,752** | **+15,290** |
| `BespokeSynthWASM.data` | 93,428 | 36,775 | 199,102 | 132,068 | **+105,674** | **+95,293** |

- The `.wasm` delta covers six DSP/note adapters (`input`, `eq`, `chorder`, `arpeggiator`, `notefilter`, `noterouter`), the placeholder module, the note-processor plan and engine loop, the MIDI-out ring and bridge calls, the bundled-kit loader, and the spawn-menu chips. It is far inside the +250 KB compressed per ten DSP adapters budget.
- The `.data` delta is the drum kit, billed separately from the DSP budget: four mono 16-bit 44.1 kHz WAVs under `wasm/resource-pack/kits/basic/` (kick 33,560, snare 21,212, hat 9,746, tom 37,088 bytes; 101,606 total, about 94 KB gzipped) plus the ~4 KB `wasm-drumkit.bsk` patch. `scripts/gen_drum_kit.py` regenerates the WAVs byte-for-byte.
- The kit is addressed by content hash (`BundledKit.cpp`), so patches reference `extras.sampleHash` like any user sample and the sampler needs no special case. It is decoded lazily at the device rate in use when a sampler first asks for it.

Retained modules: oscillator, noise, sampler, filter, gain, delay, adsr, lfo, reverb (freeverb), looper, stepsequencer, pulsetonote, transport, scale, output, mixer, compressor, chorus, waveshaper, clockdivider, drumseq, script, **input, eq, chorder, arpeggiator, notefilter, noterouter**.

Deferred from the wave-3 table: a graph `midioutput` module. Graph notes reach the selected Web MIDI port through the host pump instead ([wasm/live-instrument.md](live-instrument.md#midi-out-and-clock)), which covers the acceptance cases without a second place to configure the port.

### Catalog wave 4 (#127)

The issue calls this "catalogue wave 3"; the code calls it wave 4, after the Input/EQ wave above. The modules, engine additions and shared pieces are listed in [wasm/audio.md](audio.md#catalog-wave-4-127-voices-note-fx-stereo-fx-vocoder-send-modulators).

**`CORE_SOURCES` audit.** The rule from the issue: compile a desktop `.cpp` only when it is already UI-free and deterministic; otherwise lift the per-sample kernel. No file was added to `CORE_SOURCES` in this wave.

| Desktop source | Blocker | Decision |
| --- | --- | --- |
| `FMVoice`, `KarplusStrongVoice` | `IMidiVoice`/`IVoiceParams`/`PolyphonyMgr`/`EnvOscillator`, `gTime`/`gBufferSize` globals, `Profiler.h`; `KarplusStrongVoice` also pulls `SingleOscillatorVoice` and `juce_core` | Kernels lifted into `FmSynthModuleAdapter` / `KarplusStrongModuleAdapter` on `PolyVoiceAdapter` |
| `Granulator` | UI-free, but reads `gTime`, randomizes with `ofRandom` (unseeded, so renders are not reproducible), and needs `readerwriterqueue`, `Profiler.h`, `juce_dsp` | Grain scheduler lifted into `SeaOfGrainModuleAdapter` with a per-voice seeded RNG |
| `FFT.cpp` (Mayer) | UI-free | Not shipped: PFFFT won the benchmark below. Compiled into the test target only, for `test_fft_benchmark` |
| `Vocoder`, `BitcrushEffect`, `DistortionEffect`, `EQModule`, `AudioSend`, `SeaOfGrain`, `FMSynth`, `KarplusStrong` | `IDrawableModule`, `Slider`/`Checkbox`/`DropdownList`, `ModularSynth.h` | Per-sample code lifted into the adapter (or `dsp/` when shared) |
| `NoteStepSequencer`, `Capo`, `NoteChance`, `PitchBender`, `EnvelopeModulator`, `Ramper` | `IDrawableModule`, `NoteEffectBase`, `UIGrid`, `PatchCableSource`, `ModularSynth.h` | Rebuilt on `NoteTransformAdapter` / note-source and modulation-source roles; `envelope` reuses `dsp::Envelope`; `ramper` keeps its own per-sample line, since `Source/Ramp` is driven by absolute millisecond timestamps rather than beats |

**FFT: PFFFT, by benchmark.** `wasm/third_party/pffft` (BSD, vendored; SSE path → wasm SIMD128) sits behind `dsp::RealFft` (`dsp/Fft.h`), shared by `vocoder` and `AudioAnalysis::computeSpectrum`. `test_fft_benchmark` compares a forward real FFT at N = 1024 under Node (Release, SIMD): PFFFT 2.3–3.5 µs vs `Source/FFT.cpp` 13.8–22 µs, 4–6× across runs. The test fails if PFFFT is ever slower. `RealFft` takes sizes 2^a·3^b·5^c with a ≥ 5 and rejects others instead of crashing.

**Size record.** Release (`-O3`, LTO, closure, SIMD) `wasm/dist`, gzip -9. The `.wasm` baseline is `wasm/size-budget.json` (the last release build before the wave):

| Artifact | Before: gzip | After: raw | After: gzip | Delta gzip |
| --- | --- | --- | --- | --- |
| `BespokeSynthWASM.wasm` | 413,819 | 1,251,727 | 467,071 | **+53,252** (+52.0 KiB) |
| `BespokeSynthWASM_audio.wasm` | 209,475 | 633,958 | 245,532 | **+36,057** (+35.2 KiB) |
| `.wasm` total | 623,294 | | 712,603 | **+89,309** (+87.2 KiB, 19% of the 450 KiB allowance) |
| `BespokeSynthWASM.data` | 132,068 | 469,254 | 261,874 | **+129,806** |

- The `.wasm` growth covers 15 adapters (the table in audio.md), the note-sequencer grid, `PolyVoiceAdapter`, `NoteTransformAdapter`, PFFFT, the EQ curve, the engine additions, module help, the hover/spawn-menu help UI, and desktop savestate import. Both modules compile the same adapters, so each adapter is paid for twice. That is well inside the issue's ~+450 KB compressed for ~18 adapters.
- The `.data` items are billed outside the `.wasm` budget: the granular pad `samples/tonal/pad.wav` (70,604 B, 69 KB gzipped: mono 16-bit **22.05 kHz**, since its 14 harmonics of C4 top out near 3.7 kHz), the font atlas with Latin-1, Turkish and Cyrillic for translated tooltips (89,272 → 204,408 B, 35.6 → 74.9 KB gzipped), `help/module_help.json` (57,557 B, 17 KB gzipped) and `demos/` (26,855 B, 3.6 KB gzipped).
- **CI.** `npm run test:size` (`scripts/check_wasm_size.py`) gzips both `.wasm` files and writes the table to the job summary. It warns over baseline + allowance and fails more than `failOverBudgetPercent` (10%) over. A PR that needs more raises `allowance` in `wasm/size-budget.json` and records why here. The resource pack is not budgeted; the bullet above is its record.

Retained modules: the wave-3 list plus **fmsynth, karplusstrong, seaofgrain, notechance, capo, pitchbender, notesequencer, bitcrush, distortion, stereowidth, pingpongdelay, vocoder, send, envelope, ramper** (wave 4) and **pressuretocv, slidetocv** (#159).

## Issue Comment Summary

Use the following decision summary in the tracking issue: **Accepted A, incremental adapter ports. `Oscillator.cpp` is already WASM-safe DSP, but `SingleOscillator` is a desktop UI module with a large `IDrawableModule` dependency closure. We will port behavior through WASM adapters, measure binary growth per ten modules, and defer shared-interface extraction until adapter duplication demonstrates a stable seam.**
