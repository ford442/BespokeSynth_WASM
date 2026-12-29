# WebGL2 Fallback Renderer

BespokeSynth WASM's production renderer remains **WebGPU/WGSL**. The WebGL2 backend is an opt-in reference path for visual debugging, Playwright screenshots, and safer iteration on UI visuals when WebGPU output is hard to inspect.

## Selecting a Renderer

Use URL flags:

```text
?renderer=webgpu
?renderer=webgl
?webgl
?webgl2=1
?webgpu
```

WebGL2 is **opt-in only**. With no flag and no stored choice, the app requests WebGPU and, if that fails, shows a "WebGPU Unavailable" notice with an **Enable WebGL2 fallback** button (it stores the choice and reloads with `?renderer=webgl`). It never switches silently.

The header **Renderer** dropdown persists the choice in `localStorage` (`bespokesynth.renderer`) and reloads with the matching `?renderer=` parameter.

Automation can read:

```js
window.rendererType       // 'webgpu' | 'webgl'
window.usingWebGPU
window.usingWebGL
window.rendererFallbackReason
window.__bespoke.captureScreenshot()
window.__bespoke.getRendererBackend()
```

Set the backend **before** `bespoke_init()` from TypeScript:

```js
Module._bespoke_set_renderer_backend(1); // 0 = WebGPU, 1 = WebGL2
```

## Shared Patch State

Both backends render the same `ModuleCanvas` graph:

- Module positions, ports, and connections
- Transport / scale singleton modules
- Runtime theme overrides via `bespoke_set_theme_color()`

All canvas code programs against the shared `Renderer2D` interface (`wasm/include/BespokeWasm/Renderer2D.h`).

## WebGL2 Debug Modes

Available when `?renderer=webgl` (header **Debug** dropdown or `bespoke_set_webgl_debug_mode()`):

| Mode | Value | Effect |
|------|-------|--------|
| Normal | 0 | Default visual parity path |
| Wireframe | 1 | Thin stroke lines for paths |
| Connection debug | 2 | Highlights cable endpoints |
| Simplified modules | 3 | Flat rects instead of rounded panels |

## Screenshots

```js
await window.__bespoke.captureScreenshot();
// Header button or Ctrl+Shift+S
```

`captureCanvasScreenshot()` (`src/rendererMode.ts`) calls `bespoke_render()` and then `canvas.toDataURL()` in the same task, on both backends. Within that task the WebGPU current texture (or the WebGL2 drawing buffer) still holds the frame, so no GPU readback is needed. There is no C++ capture API: the synchronous WebGPU readback it used to have could not work without Asyncify/JSPI (`mapAsync` never resolved in a spin loop).

Both canvases are opaque. WebGL2 uses `alpha: false` with the same blend state as the WebGPU pipelines, and the WebGPU surface uses `alphaMode: opaque`. Every screenshot pixel has alpha 255 (`tests/e2e/runtime-safety.spec.ts`).

When WebGL2 is explicitly requested (`?renderer=webgl` / render-test), the shell also enables `preserveDrawingBuffer` (`bespoke_set_webgl_preserve_drawing_buffer(1)`), so a readback outside the rendering task works there too.

### Cropping

The rect is in canvas (device) pixels, the size of the captured image.

```js
await window.__bespoke.captureScreenshot({ x: 0, y: 40, width: 800, height: 500 });
```

### Callbacks

```js
window.__bespoke.onScreenshotCaptured((dataUrl, { width, height, backend }) => {
  // e.g. post to an agent or CI artifact store
});
```

## Render test mode

Canonical scene for PNG diffing:

```text
?renderTest=1
?renderer=webgl&renderTest=1
```

```js
Module._bespoke_set_render_test_mode(1);   // 2 = drum bus, 3 = widgets, cables and clip rects
Module._bespoke_get_render_test_mode();    // active scene id, 0 when off
window.__bespoke.getRenderTestScene();     // same, from the public API
```

`?renderTest=2` loads the second fixture: drumseq → kick/snare/hat → mixer → compressor → output. `?renderTest=3` draws every widget at three sizes, cables and clip rects without a patch.

Opens `wasm/render_test.html` for quick links. Modules placed at fixed positions with known control values and cable colors.

## Text: SDF atlas + pixel font

UI text on both backends draws from one SDF atlas (`SdfFont`, `wasm/resource-pack/fonts/ui_font.bsdf`).
Both backends sample it in `glyph_color` (WebGL2 through the generated GLSL), as an R8 texture; see
[Small text](gpu-testing.md#small-text).
Layout and `textWidth()` share `SdfFont::layout`/`textWidth` and use the pixel font's baseline
convention (`kPixelFontBaselineRatio`, `textHeight() == fontSize`).

The 5x7 pixel font remains for `?debugFont=pixel`, for the font regression panel (`fontFace("pixel")`),
and as the fallback when the atlas fails to load. Both backends share `PixelFont.cpp` and `pixel_font_glyphs.inc`:

- ASCII 32–126 coverage with corrected lowercase glyphs (no shuffled/copied uppercase patterns)
- Extended glyphs: musical sharp/flat (UTF-8 U+266F/U+266D) and arrow symbols
- No forced uppercasing in `text()`
- Per-glyph `textWidth()` with narrower space advance and improved baseline metrics
- `wasm/shaders/render2d.wgsl` glyph table kept in sync via `npm run sync:font` (embedded at build time)

Visual regression overlay:

```js
Module._bespoke_set_font_test_visible(1); // toggle with 0 to hide
```

## Shaders: written once in WGSL

There is no hand-written GLSL. `wasm/shaders/render2d.wgsl` is the source for both backends:
WebGL2 runs GLSL ES 3.00 that `tools/wgsl_to_glsl` (naga) generates into `wasm/shaders/glsl/`
(`npm run gen:glsl`, checked in; CI fails if it is stale). Bindings, the uniform block and the
entry point per pipeline come from one table, `Render2DShaders.h`. See
[gpu-testing.md](gpu-testing.md#one-shader-source).

To change a shader:

1. Edit `wasm/shaders/render2d.wgsl` (a new kind of quad also needs its enum value,
   see [Draw calls](gpu-testing.md#draw-calls); a new pipeline a `BatchPipeline` value and a row in
   `kBatchPipelineShaders`).
2. `npm run gen:glsl` and commit `wasm/shaders/glsl/` with it.
3. Rebuild, check `?renderer=webgl` and `?renderer=webgpu`, and refresh the pixel baselines if the
   change is meant to be visible ([gpu-testing.md](gpu-testing.md#pixel-baselines)).

Important differences:

- The canvas toolbar's **Analyzer** button shows or hides the docked analyzer (hidden by default so it does not cover the patch). It runs its FFT in a WebGPU compute pass (`analyzer_fft.wgsl`) and draws from GPU buffers (`drawLiveWaveform`/`drawLiveSpectrum`). WebGL2 keeps the CPU path (`AudioAnalysis::computeSpectrum`): `fs_live_waveform`/`fs_live_spectrum` read `var<storage>`, which GLSL ES 3.00 lacks. `__bespoke.getAnalyzerStats()` reports `cpuFftCount`/`gpuFftCount`.
- Everything else draws with the same shaders on both backends; the pixel difference between them is a few levels on SDF edges (`render-baselines.spec.ts` checks it).
- WebGL2 enables `preserveDrawingBuffer` only for explicit WebGL/screenshot flows; fallback WebGL2 keeps it off.

## Build Notes

WebGL2 is enabled via Emscripten link flags in `wasm/CMakeLists.txt`:

```cmake
-sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
```

Both backends compile into the same WASM binary; selection happens at runtime.

## Emscripten + HTML5 Canvas Requirements

The WebGL2 path uses Emscripten's HTML5 WebGL API (`emscripten_webgl_create_context`, `emscripten_webgl_make_context_current`, `emscripten_webgl_destroy_context`). The canvas and page must satisfy:

| Requirement | WebGPU (default) | WebGL2 (`?renderer=webgl`) |
|-------------|------------------|----------------------------|
| Canvas element | `<canvas id="canvas">` must exist before `bespoke_init()` | Same |
| Context ownership | WebGPU surface binds to `#canvas` via `WGPUEmscriptenSurfaceSourceCanvasHTMLSelector` | Emscripten creates a WebGL2 context on the same element |
| Mutual exclusion | Do not call `canvas.getContext('webgl2')` before init when using WebGPU | Do not initialize WebGPU on the same canvas when WebGL2 is selected |
| `preserveDrawingBuffer` | Not required | Enabled in `WebGL2Context` for `canvas.toDataURL()` screenshots |
| COOP/COEP headers | Required for SharedArrayBuffer (webpack dev server sets these) | Same — WebGL2 works under cross-origin isolation |
| Emscripten module `canvas` | Pass `canvas` in the `createBespokeSynth({ canvas })` factory config | Same |

Probe support before init (from TypeScript or the shell):

```js
Module._bespoke_set_renderer_backend(1); // optional, before probe
const ok = Module._bespoke_is_webgl2_supported() === 1;
if (!ok) {
  const reason = Module.UTF8ToString(Module._bespoke_get_webgl2_error());
  console.warn('WebGL2 unavailable:', reason);
}
```

Init state values exposed by `bespoke_get_init_state()`:

| Value | State | Backend |
|-------|-------|---------|
| 0 | NotStarted | — |
| 1 | WebGPURequested | WebGPU |
| 2 | WebGPUReady | WebGPU |
| 6 | WebGL2Requested | WebGL2 |
| 7 | WebGL2Ready | WebGL2 |
| 3 | RendererReady | Both |
| 4 | AudioReady | Both |
| 5 | FullyInitialized | Both |
| -1 | Failed | Both |

Progress callbacks (`window.__bespoke_on_init_progress(step, detail)`) emit backend-specific steps such as `webgpu_requested` / `webgl_requested` so the UI can show the correct path.

### When WebGPU init fails

`BespokeSynthApp` does not retry with WebGL2 on its own. A synchronous failure (`bespoke_init` returns `-4`, no surface) or an asynchronous one (no adapter/device `-1`, shader/pipeline error `-2`) ends in the "WebGPU Unavailable" notice (`showWebGpuUnavailableState`), whose button opts in to WebGL2. Pipeline and shader-module creation run inside Validation/Internal/OutOfMemory error scopes, so a WGSL syntax error fails init instead of leaving a black canvas.

### Backend labels

`updateRendererStatus(backend, fallbackReason)` (`src/app/initProgress.ts`) is the one place that labels the renderer in use: the header badge ("WebGL2" when chosen, "WebGL2 fallback" after a lost WebGPU device; none for WebGPU) and the footer (`#footer-info`). When init failed, the footer says WebGPU is unavailable. Add new backend text there, not in static HTML.

### Losing the GPU after init

- **WebGPU device lost** (driver reset, `GPUDevice.destroy()`): the host replaces `#canvas` (a canvas keeps its first context type, and a lost context) and calls `bespoke_reinit_renderer`, which rebuilds only the renderer. The patch, audio and undo history are untouched. WebGPU gets one more attempt (`bespoke_reinit_renderer(0)`: asynchronous, answered through `__bespoke_on_init_complete`, given up on after 15 s). If that fails, or the device was already lost within the last minute, the renderer moves to WebGL2 (`bespoke_reinit_renderer(1)`): the one automatic switch, because the live patch would otherwise be lost. The badge then reads "WebGL2 fallback". The order is `recoveryAttempts` in `src/app/rendererRecovery.ts`. The device-lost callback is registered with `WGPUCallbackMode_AllowSpontaneous`, so it fires without anyone pumping `wgpuInstanceProcessEvents`.
- **WebGL2 context lost** (`webglcontextlost`): WebGL2 is restored on a fresh canvas the same way, retrying after 0.5 s and 2 s. If every attempt fails, the status screen offers a reload.
- **Stale swapchain**: when `GetCurrentTexture` returns `Outdated` or `Lost`, the surface is configured again and the texture requested once more. A devicePixelRatio change without a resize (dragging the window to another monitor) is caught by a `matchMedia('(resolution: Xdppx)')` listener, which resizes the canvas. If WebGL2 is also unavailable, `bespoke_get_webgl2_error()` returns a human-readable reason (missing canvas, blocked WebGL, or canvas already bound to another API).
