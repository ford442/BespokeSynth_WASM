# Agent instructions

The commands and rules for this repository are in [CLAUDE.md](CLAUDE.md); follow them, whichever
agent you are. Reference detail is in [docs/wasm/](docs/wasm/README.md), and desktop architecture in
[docs/DEVELOPER_CONTEXT.md](docs/DEVELOPER_CONTEXT.md).

Below are only the notes that apply to one environment.

## Cursor Cloud specific instructions

These notes cover non-obvious gotchas discovered while setting up this environment. Standard commands are in [CLAUDE.md](CLAUDE.md#commands).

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
