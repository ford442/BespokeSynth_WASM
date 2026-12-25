# WASM contributor guide

Start here for the browser port. The WASM build is a distinct implementation from the desktop app: changes under `Source/` are not automatically included in the browser artifact.

1. Read [architecture.md](architecture.md) to find the TypeScript, bridge, renderer, and audio boundaries.
2. Use [roadmap.md](roadmap.md) to select an in-scope milestone.
3. Follow [webgl-fallback.md](webgl-fallback.md) for renderer debugging and screenshots, [gpu-context.md](gpu-context.md) for adapter/device setup, HiDPI, and device-lost handling, and [gpu-testing.md](gpu-testing.md) for the shared WGSL/GLSL shaders, pixel baselines on WebGPU, WebGL2, Firefox and WebKit, and `?gpuProfile=1`.
4. Read [audio.md](audio.md), [samples.md](samples.md), [module-porting.md](module-porting.md), [live-instrument.md](live-instrument.md) (MIDI, QWERTY, undo, tuning, touch, scripts), [patches-and-sessions.md](patches-and-sessions.md) (patch loading, the session, recovery, share links), or [python.md](python.md) before changing those systems.
5. Read [resources.md](resources.md) before changing the WASM preload / `.data` packaging.

Build with `npm run build:wasm` (Release) or `npm run build:wasm:debug`; run `npm run dev` for the browser UI.

**Emscripten:** install and activate the version in [`.emscripten-version`](../../.emscripten-version) (currently **6.0.12**). The WASM target requires the `emdawnwebgpu` port; older 3.1.x SDKs fail at compile time. See [`wasm/README.md`](../../wasm/README.md) for install steps.

Historical reports are summarized in [changelog.md](changelog.md), not used as current implementation guidance.

Current system details and commands live in [`wasm/README.md`](../../wasm/README.md).
