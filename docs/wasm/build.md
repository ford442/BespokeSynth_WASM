# Building

Toolchain setup, the build scripts and what they produce. Day-to-day commands are in [CLAUDE.md](../../CLAUDE.md); hosting the result is in the [deployment guide](../DEPLOYMENT_GUIDE.md).

## Prerequisites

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

## Building steps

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

## Codespaces

In GitHub Codespaces or environments without persistent Emscripten:
```bash
cd wasm && ./codespace_build.sh
```

This installs Emscripten and builds in one step.

## npm build flow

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
     ├─ Write index.html (scripts/html-shell-plugin.cjs), with preload links for the UI module (scripts/wasm-preloads.cjs)
     └─ Output dist/bundle.[hash].js
```

## WASM build script flow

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

## Output layout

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

## References

- [Emscripten](https://emscripten.org/docs/), [WebGPU](https://gpuweb.github.io/gpuweb/), [WGSL](https://www.w3.org/TR/WGSL/), [SDL2 audio](https://wiki.libsdl.org/SDL_OpenAudioDevice)
- [Bespoke Synth documentation](https://www.bespokesynth.com/docs/)
