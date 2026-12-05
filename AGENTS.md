# Agent Instructions for BespokeSynth WASM

This file contains instructions for AI agents working on the BespokeSynth WASM project.

## 1. Project Overview

**BespokeSynth** is a software modular synthesizer designed for live-patching and personalized workflow construction. This repository focuses on the browser **WebAssembly (WASM) port**, using WebGPU or WebGL2 for rendering and AudioWorklet backends with SDL2 fallback for audio.

### Dual Build Architecture

This project maintains TWO distinct build targets:

| Aspect | Desktop Build | WASM Build |
|--------|--------------|------------|
| **Framework** | JUCE | Emscripten |
| **Graphics** | OpenGL via NanoVG | WebGPU or WebGL2 (custom renderers) |
| **Audio** | JUCE Audio | AudioWorklet, with SDL2 fallback |
| **Build System** | CMake + Ninja | Emscripten + CMake |
| **Entry Point** | `Source/MainComponent.cpp` | `wasm/src/WasmMain.cpp` |
| **Module Count** | 370+ modules | Subset (demo architecture) |

**Important**: The WASM build has its own modules and host, but compiles a subset of shared `Source/` DSP and utility files. Verify WASM compatibility when changing shared code.

## 2. Technology Stack

### Core Technologies
- **Language**: C++20 (WASM build; `std::span`, designated initializers, `[[nodiscard]]`)
- **Build System**: CMake 3.16+
- **WASM Toolchain**: Emscripten SDK 6.0.12+ (pinned in `.emscripten-version`) with `emdawnwebgpu` port
- **Graphics API**: WebGPU (WGSL) and WebGL2 (GLSL)
- **Audio**: AudioWorklet, with SDL2 fallback
- **Frontend**: TypeScript 5.3+, Webpack 5
- **Shaders**: WGSL (WebGPU Shading Language)

### Third-Party Dependencies (`libs/`)
- **JUCE**: Audio framework (subset for WASM)
- **jsoncpp**: JSON parsing
- **nanovg**: Vector graphics (desktop only)
- **pybind11**: Python bindings (desktop only)
- **ableton-link**: Ableton Link synchronization
- **tuning-library**: Microtonal tuning support
- **exprtk**: Expression evaluation
- **freeverb**: Reverb effect implementation
- And others (see `libs/CMakeLists.txt`)

## 3. Project Structure

```
BespokeSynth_WASM/
├── Source/                      # Shared core synth code (370+ modules)
│   ├── ModularSynth.cpp         # Desktop: Main synth engine
│   ├── ModuleFactory.cpp        # Module registry
│   ├── IDrawableModule.cpp      # Base class for all modules
│   ├── SynthGlobals.cpp         # Global definitions
│   └── ...                      # 300+ module implementations
│
├── wasm/                        # WASM-specific implementation
│   ├── CMakeLists.txt           # Emscripten build configuration
│   ├── build.sh                 # Build script
│   ├── shell.html               # Emscripten HTML template
│   ├── src/                     # WASM C++ sources
│   │   ├── WasmMain.cpp         # Entry point
│   │   ├── WasmBridge*.cpp      # JS/C++ bridge (split by subsystem)
│   │   ├── WebGPUContext.cpp    # WebGPU device management
│   │   ├── WebGPURenderer.cpp   # 2D rendering implementation
│   │   ├── SDL2AudioBackend.cpp # Audio callback handling
│   │   └── Knob.cpp             # UI control implementation
│   ├── include/BespokeWasm/     # WASM headers
│   │   ├── WasmBridge.h
│   │   ├── WebGPUContext.h
│   │   ├── WebGPURenderer.h
│   │   ├── SDL2AudioBackend.h
│   │   └── Knob.h
│   ├── shaders/                 # WGSL shader source
│   │   └── render2d.wgsl        # 40+ specialized shaders
│   ├── types/                   # TypeScript definitions
│   │   └── bespoke-synth.d.ts
│   └── tests/                   # Test files
│       └── test_main.cpp
│
├── libs/                        # Third-party dependencies
│   ├── JUCE/                    # JUCE framework
│   ├── nanovg/                  # Vector graphics
│   ├── jsoncpp/                 # JSON parsing
│   └── ...                      # Other libraries
│
├── src/                         # TypeScript frontend
│   ├── index.ts                 # Main app entry
│   ├── index.html               # HTML template
│   └── styles.css               # Styles
│
├── resource/                    # Runtime resources (fonts, presets, etc.)
├── scripts/                     # Build/util scripts
├── CMakeLists.txt               # Root CMake config (desktop)
├── package.json                 # NPM configuration
├── tsconfig.json                # TypeScript config
├── webpack.config.js            # Webpack configuration
└── justfile                     # Just command runner (Linux)
```

## 4. Build Commands

### Prerequisites

**For WASM Build:**
- Emscripten SDK 6.0.12+ (pinned in `.emscripten-version`) with `emdawnwebgpu` port
- CMake 3.16+
- Node.js 22.15+ and npm 9+

**For Desktop Build:**
- CMake 3.16+
- Ninja (recommended)
- Platform-specific tools (see `CONTRIBUTING.md`)

### WASM Build (Primary Target)

```bash
# Build WASM only (requires Emscripten)
./wasm/build.sh

# Or via npm
npm run build:wasm

# Full build (WASM + Webpack)
npm run build

# Webpack only (no WASM rebuild)
npm run build:web-only
```

### Desktop Build (Secondary)

```bash
# Linux/macOS using just
just build                    # Build with auto-configure
just configure Release        # Configure CMake
just run                      # Build and run

# Or using CMake directly
git submodule update --init --recursive
cmake -Bignore/build -DCMAKE_BUILD_TYPE=Release
cmake --build ignore/build --parallel 4
```

### Development Server

```bash
# Webpack dev server with hot reload (port 8080)
npm run dev

# Serve built dist/ on port 8000 with COOP/COEP (AudioWorklet backend works)
npm run serve
```

### NPM Scripts

```bash
npm run build           # Full production build (WASM once, then webpack)
npm run build:wasm      # WASM only
npm run build:webpack   # Webpack bundling (ts-loader type-checks)
npm run build:web-only  # Webpack only (no WASM rebuild)
npm run dev             # Development server
npm run clean           # Clean build artifacts
npm run clean:all       # Clean including node_modules
npm run lint            # ESLint
npm run type-check      # TypeScript check (no emit)
```

## 5. Code Style Guidelines

### C++ Formatting

- **Formatter**: Use `clang-format` with project's `.clang-format` file
- **Style**: WebKit-based with customizations
- **Key Settings**:
  - Indent: 3 spaces
  - Brace style: Custom (Allman-like with modifications)
  - Namespace indentation: All
  - Max empty lines: 2
  - Include sorting: Disabled (`SortIncludes: false`)

**Example:**
```cpp
namespace bespoke {
   namespace wasm {

      class MyClass {
      public:
         MyClass();
         
         void doSomething();
         
      private:
         int mMemberVariable;
      };

   } // namespace wasm
} // namespace bespoke
```

### Naming Conventions

| Type | Convention | Example |
|------|------------|---------|
| Classes | `PascalCase` | `WebGPURenderer` |
| Methods | `camelCase` | `initializeAsync` |
| Member variables | `mPascalCase` | `mDevice` |
| Global functions (C API) | `bespoke_snake_case` | `bespoke_init` |
| Constants | `kCamelCase` | `kVersion` |
| Macros | `UPPER_SNAKE_CASE` | `EMSCRIPTEN_KEEPALIVE` |

### TypeScript/JavaScript

- Strict mode enabled
- ES2020 target
- DOM and DOM.Iterable libs
- Interface naming: `PascalCase`
- Enum naming: `PascalCase`

## 6. Architecture Details

### WASM Bridge API (C/C++ → JavaScript)

The `WasmBridge*.cpp` files expose a C API using `EMSCRIPTEN_KEEPALIVE`; declarations are in `wasm/include/BespokeWasm/WasmBridge.h`:

```cpp
// Initialization
int bespoke_init(int width, int height, int sampleRate, int bufferSize);
void bespoke_shutdown(void);
void bespoke_process_events(void);  // Process async WebGPU events

// Rendering
void bespoke_render(void);
void bespoke_resize(int width, int height);

// Input
void bespoke_mouse_move(int x, int y);
void bespoke_mouse_down(int x, int y, int button);
void bespoke_mouse_up(int x, int y, int button);
void bespoke_mouse_wheel(float deltaX, float deltaY);
void bespoke_key_down(int keyCode, int modifiers);
void bespoke_key_up(int keyCode, int modifiers);

// Transport
void bespoke_play(void);
void bespoke_stop(void);
void bespoke_set_tempo(float bpm);
float bespoke_get_tempo(void);

// State queries
int bespoke_get_init_state(void);
const char* bespoke_get_init_error(void);
int bespoke_is_fully_initialized(void);

// Panel management
int bespoke_get_panel_count(void);
const char* bespoke_get_panel_name(int panelIndex);
int bespoke_is_panel_loaded(int panelIndex);
int bespoke_is_panel_running(int panelIndex);
```

### Initialization States

The WASM bridge tracks initialization through distinct WebGPU and WebGL2 graphics states:

```cpp
enum class InitState {
    NotStarted = 0,      // Initial state
    WebGPURequested = 1, // WebGPU async init started
    WebGPUReady = 2,     // Adapter/device acquired
    RendererReady = 3,   // Pipelines created (both backends)
    AudioReady = 4,      // Audio backend ready
    FullyInitialized = 5,// All subsystems ready
    WebGL2Requested = 6, // WebGL2 context creation started
    WebGL2Ready = 7,     // WebGL2 context acquired
    Failed = -1          // Initialization failed
};
```

**Critical**: Always check `bespoke_is_fully_initialized()` before rendering or audio operations.

### Renderer Abstraction (WebGPU + WebGL2)

All UI code renders through `Renderer2D` (`wasm/include/BespokeWasm/Renderer2D.h`):

| Backend | Implementation | Use case |
|---------|----------------|----------|
| WebGPU (default) | `WebGPURenderer` | Production quality, full WGSL shader set |
| WebGL2 (opt-in) | `WebGL2Renderer` | Debugging, Playwright screenshots, GLSL reference |

**Select backend before init:**

```js
Module._bespoke_set_renderer_backend(1); // 0=WebGPU, 1=WebGL2
```

Or from the browser: `?renderer=webgl`, header dropdown, `localStorage.bespokesynth.renderer`, or **Ctrl+Shift+R** (reloads with the other backend).

If WebGPU initialization fails, the recovery notice offers an explicit WebGL2 fallback. A WebGPU device lost after init, or a lost WebGL2 context, moves the renderer to WebGL2 on a fresh canvas and keeps the patch (`bespoke_reinit_renderer`).

### Screenshots for agents & CI

Both backends capture with `canvas.toDataURL()` in the same task as a `bespoke_render()` call, so WebGPU and WebGL2 screenshots work alike and are opaque (alpha 255). The crop rect is in canvas (device) pixels.

```js
// After the app is ready
await window.__bespoke.captureScreenshot();
await window.__bespoke.captureScreenshot({ x: 0, y: 40, width: 800, height: 500 }); // crop
window.__bespoke.onScreenshotCaptured((dataUrl, info) => { /* post to agent */ });
```

Keyboard shortcut: **Ctrl+Shift+S**. Header **Screenshot** button also works.

### Render test / visual regression

Load a canonical module graph (transport, scale, osc→filter→gain→output, LFO→filter CV):

```text
?renderTest=1
?renderer=webgl&renderTest=1   # recommended for PNG diffing
```

```js
Module._bespoke_set_render_test_mode(1);
```

Harness page: `wasm/render_test.html`. Floating renderer FAB appears with `?debug=1`.

See [docs/webgl-fallback.md](../docs/webgl-fallback.md) for debug modes, screenshot workflow, and WGSL→GLSL porting notes.

### WebGPU Renderer

The WebGPU renderer implements a NanoVG-like API for 2D UI rendering:

- `fillColor()`, `strokeColor()` - Color management
- `rect()`, `roundedRect()` - Basic shapes
- `fill()`, `stroke()` - Drawing operations
- `text()` - Text rendering
- `drawKnob()`, `drawSlider()`, `drawVUMeter()` - UI controls
- `drawCableWithSag()` - Patch cables with physics simulation

### Shader Pipeline

Shaders are written in WGSL (WebGPU Shading Language) and located in `wasm/shaders/render2d.wgsl`:

- `vs_main` - Vertex shader for 2D rendering
- `fs_solid` - Solid color fragment shader
- `fs_knob_highlight` - 3D radial gradient for knobs
- `fs_wire_glow` - Glowing cable effect
- `fs_slider_track/fill/handle` - Slider components
- `fs_neon_wire` - Animated rainbow wire effect
- `fs_beat_pulse` - Pulsing ring animation
- And 40+ more specialized shaders

### Audio System

- **Backend**: The AudioWorklet engine runs a separate DSP-only WASM module; ring and port worklet backends and SDL2 provide fallbacks. See [docs/wasm-audio.md](docs/wasm-audio.md).
- **Threading**: The worklet engine receives graph snapshots and events from the UI; avoid allocations and locks in audio processing.
- **Sample Rate**: Typically 44100 Hz
- **Buffer Size**: Configurable (default 512 samples)

## 7. Testing Strategy

### WASM Testing

1. **Build verification**: Run `./wasm/build.sh` - must complete without errors
2. **Browser testing**: Test in Chrome 113+, Edge 113+, Firefox Nightly
3. **WebGPU validation**: Check browser console for WebGPU errors
4. **Audio testing**: Verify audio context initialization

### Test Files

- `wasm/tests/test_main.cpp` - Basic WASM test harness covering:
  - Math operations
  - Memory allocation
  - String operations
  - Vector operations
  - Audio buffer simulation

### Expected Console Output (Successful Init)

```
BespokeSynth WASM: Initializing (width×height, 44100Hz, 512 samples)
WasmBridge: starting async WebGPU initialization
WebGPUContext: Adapter found, requesting device
WebGPUContext: Device acquired
WebGPURenderer: Initialization complete
BespokeSynth WASM: Initialization complete
```

SDL2 is initialized only if selected as the audio fallback during playback.

## 8. Security Considerations

- The WASM virtual file system is sandboxed
- Patches are stored in IndexedDB (`src/patchStorage.ts`); sample bytes live in the Origin Private File System, keyed by content hash
- Audio requires user interaction to start (browser policy)
- WebGPU requires secure context (HTTPS or localhost)
- COOP/COEP headers required for SharedArrayBuffer (configured in webpack)

## 9. Common Issues & Solutions

### WebGPU Initialization Fails
- Check browser compatibility (Chrome/Edge 113+)
- Verify WebGPU flags are enabled
- Check for "WebGPU Required" message in UI

### Audio Issues
- Ensure browser audio permissions are granted
- Check sample rate compatibility (typically 44100 Hz)
- Verify `bespoke_is_fully_initialized()` before audio operations

### Build Errors
- **Missing Emscripten**: Install/activate emsdk
- **CMake version**: Requires 3.16+
- **emdawnwebgpu port**: Use Emscripten 6.0.3+ (see `.emscripten-version`)

### Callback Signature Warning
The `emdawnwebgpu` port uses Dawn's callback-info structs and `WGPUStringView`.
Match callback signatures to the headers shipped with the pinned Emscripten SDK.

### depthSlice Usage
Always use `WGPU_DEPTH_SLICE_UNDEFINED` for 2D rendering operations.

## 10. Development Workflow

### Making Changes

1. **C++ changes**: Edit files in `wasm/src/` or `Source/`
2. **Build**: Run `./wasm/build.sh`
3. **Test**: Open `http://localhost:8080/` after `npm run dev`
4. **Check console**: Look for errors during initialization

### Adding New UI Controls

1. Add control class in `wasm/src/` (follow `Knob.cpp` pattern)
2. Add rendering methods to `WebGPURenderer`
3. Add shader variants in `wasm/shaders/render2d.wgsl` if needed
4. Expose to JavaScript via the appropriate `WasmBridge*.cpp` file

### Adding Shaders

1. Edit `wasm/shaders/render2d.wgsl`
2. The build embeds shader sources using `scripts/embed_shaders.cmake`
3. Create pipeline in `createPipelines()`
4. Add rendering method that uses the pipeline

## 11. CI/CD

The WASM checks run in `.github/workflows/wasm-ci.yml`. The desktop project also uses Azure Pipelines (`azure-pipelines.yml`) with build matrices for:
- macOS (x64/arm64 universal binary)
- Windows (x64)
- Linux (x64)
- Code formatting checks

## 12. Pre-Commit Checklist

Before submitting changes:

- [ ] Read relevant sections of `CONTRIBUTING.md` and `DEVELOPER_CONTEXT.md`
- [ ] Run `./wasm/build.sh` - build completes successfully
- [ ] Check WebGPU callback signatures against the pinned Emscripten/Dawn API
- [ ] Verify depthSlice usage: `WGPU_DEPTH_SLICE_UNDEFINED` for 2D
- [ ] Run `clang-format` on modified C++ files
- [ ] Test in a WebGPU-capable browser
- [ ] Check initialization state tracking is maintained

## 13. Key Resources

| File | Purpose |
|------|---------|
| `docs/wasm/README.md` | Canonical WASM contributor entry point, architecture, roadmap, and debugging links |
| `wasm/README.md` | Current build options and renderer/runtime reference |
| `docs/DEVELOPER_CONTEXT.md` | Desktop architecture; links to canonical WASM docs |
| `CONTRIBUTING.md` | General contribution guidelines |
| `CODE_OF_CONDUCT.md` | Community guidelines |

## 14. License

GNU General Public License v3.0 - See `LICENSE` file.

---

*Note: This project maintains two distinct codebases (Desktop and WASM). When in doubt, prioritize WASM compatibility for this repository.*

## Cursor Cloud specific instructions

These notes cover non-obvious gotchas discovered while setting up this environment. Standard commands live in `package.json` scripts and section 4 above.

### Emscripten toolchain (important)
- The pinned `.emscripten-version` is **6.0.12**. WASM sources require `--use-port=emdawnwebgpu` and the modern Dawn WebGPU API (`WGPUStringView`, `WGPURequest*CallbackInfo`, `userdata1/2`). Emscripten 3.1.50 and older fail at compile with `clang++: error: unknown argument: '--use-port=emdawnwebgpu'`.
- `wasm/build.sh` discovers emsdk via `EMSDK`, repo-local `emsdk/`, `$HOME/emsdk`, or an activated `emcc` on `PATH`. If `emcc` is missing, install/activate the pinned version and `source emsdk_env.sh`.
- `npm run build:wasm` replaces `wasm/dist/` with `BespokeSynthWASM.{js,wasm,data}`, `BespokeSynthWASM_audio.{js,wasm}` and the bare `index.html` shell. It is required before the web app can initialize (no WASM artifacts are committed). The `.data` preload bundle is the minimal `wasm/resource-pack/` (~200 KB, [docs/wasm/resources.md](docs/wasm/resources.md)).

### npm install
- CI uses `npm ci` with the committed `package-lock.json`. Locally, `npm install` is fine when the lockfile is unchanged.

### Running / rendering (headless & browsers)
- Dev server: `npm run dev` serves on `http://localhost:8080` (webpack, with COOP/COEP headers). It starts even without WASM artifacts, but the synth will not initialize until `wasm/dist` exists.
- Headless/VM Chrome cannot create a hardware GL context. The default desktop Chrome fails WebGL2 init with `WebGL2 context creation failed — the canvas may already be bound to WebGPU`, and WebGPU is also unavailable. Use SwiftShader: launch Chromium with `--use-gl=angle --use-angle=swiftshader-webgl` (already set for the `chromium` project in `playwright.config.ts`).
- The reliable way to run/screenshot the app headlessly is **Playwright** (`npm run test:e2e -- --project=chromium`), which serves `dist/` on port `9876` and forces the WebGL2 backend. Requires `npx playwright install chromium` and a prior `npm run build` (or `build:web-only`) so `dist/` exists.
- Useful URL params: `?renderer=webgl` (force WebGL2, best for headless) and `?renderTest=1` (loads a canonical Transport/Scale/Osc→Filter→Gain→Output + LFO patch). Clicking the header **Play** button starts the transport (Output VU meters and the bottom-right scope become active).
