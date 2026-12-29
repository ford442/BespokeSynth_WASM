# GPU context creation

How the WASM build sets up its WebGPU and WebGL2 rendering contexts, and the invariants later GPU work (compute analyzers, SDF text, MSAA, timestamp-based frame timing) depends on. See [webgl-fallback.md](webgl-fallback.md) for renderer selection and screenshots.

## WebGPU adapter/device options (`wasm/src/WebGPUContext.cpp`)

- **Power preference**: low power unless `?gpu=high` or the stored preference asks for high performance (`bespoke_set_gpu_power_preference`, `src/gpuPower.ts`); the canvas redraws only when something changed ([render-scheduling.md](render-scheduling.md)).
- **Required limits**: default limits, plus one raised field. Everything the renderer and analyzers create fits the WebGPU defaults (the largest buffer is the per-frame vertex buffer; the analyzer FFT is one 256-invocation workgroup with 4 KiB of workgroup memory and 2 KiB of storage buffers), so `requiredLimits` is *not* a copy of the adapter's limits — a full copy can make `requestDevice` fail on multi-adapter machines. The one field that scales with the user's hardware is `maxTextureDimension2D`: the surface is sized in physical pixels (see [HiDPI](#hidpi--devicepixelratio)), so it is raised to the adapter's value when that exceeds the default 8192. Raise another field here only together with the code that needs it.
- **Required features**: none, unless the page was opened with `?gpuProfile=1`: then `WGPUFeatureName_TimestampQuery` is requested, and only if `wgpuAdapterHasFeature()` reports it, for `GpuPassTimer` (see [gpu-testing.md](gpu-testing.md#gpu-profiling-gpuprofile1)). Add any other feature in the same change that uses it, behind whatever switches that use on.
- **Device-lost callback**: `WGPUDeviceDescriptor.deviceLostCallbackInfo` uses `WGPUCallbackMode_AllowSpontaneous`. In emdawnwebgpu, `AllowProcessEvents` callbacks fire only inside `wgpuInstanceProcessEvents`, and nothing pumps that after init (`bespoke_render` still pumps it once per frame for any future `AllowProcessEvents` callback). A lost device (GPU driver reset, browser reclaim, `GPUDevice.destroy()`) sets `WebGPUContext::isDeviceLost()`, so `bespoke_render()` stops issuing commands. Then `window.__bespoke_on_device_lost()` lets `CanvasHost` rebuild the renderer on a fresh canvas: on WebGPU once more, or on WebGL2 (`bespoke_reinit_renderer`; see [webgl-fallback.md](webgl-fallback.md#losing-the-gpu-after-init)). The loss raised by our own teardown (`releaseGpuResources()`, flagged by `isTearingDown()`) is ignored.
- **Error scopes**: shader-module and resource creation run between `WebGPUContext::pushErrorScopes()` and `popErrorScopes()` (Validation, Internal, OutOfMemory). The pops resolve asynchronously; pipeline errors arrive through each pipeline's own callback ([Start-up](#start-up)). Init continues or fails with `-2` once both have answered.
- **Uncaptured error callback**: logs validation/OOM/internal errors and increments a per-context counter. `window.__bespoke.getGpuHealth().uncapturedErrorCount` and `bespoke_get_gpu_uncaptured_error_count()` expose it; the count starts at zero for each new WebGPU context and is zero for WebGL2 or before initialization. Errors handled by an error scope are not included. Callback userdata is an opaque, never-reused token rather than a context pointer, so a late callback after device release cannot access a destroyed context or affect a replacement's count.

## Surface configuration

- **Usage**: `RenderAttachment` only. Screenshots read the canvas with `toDataURL()` in the rendering task, so the surface needs no `CopySrc`.
- **Outdated / Lost**: `beginFrame()` reconfigures the surface at the size the host last passed, then retries `GetCurrentTexture` once, instead of returning null every frame.
- **Suboptimal handling**: when `wgpuSurfaceGetCurrentTexture()` reports `SuccessSuboptimal` (canvas size or format drifted from the configured surface — a resize or DPR change the app hasn't reconfigured for yet), `WebGPUContext` still presents that frame, then reconfigures at the start of the *next* `beginFrame()`, per the WebGPU spec's guidance for suboptimal surfaces.
- **Clear colour**: `kCanvasClearColor` (`GpuContextUtils.h`), the same on both backends.
- **Present mode / alpha mode**: `Fifo`, `Opaque` (matches WebGL2's `alpha: false`).
- **Format**: `navigator.gpu.getPreferredCanvasFormat()` (the first entry of the surface capabilities, `chooseSurfaceFormat`), used for the surface, its view and every pipeline's colour target. It is never an `-srgb` format, so colours are stored unconverted, as in WebGL2's default framebuffer ([gpu-testing.md](gpu-testing.md#colour)).

## HiDPI / devicePixelRatio

The canvas backing store is sized in **physical** (device) pixels; all layout, hit-testing, and mouse-event coordinates elsewhere in the app stay in **logical** (CSS) pixels — the standard HiDPI canvas technique.

- **One place decides the size**: `computeCanvasSize` (`src/app/canvasSize.ts`), called by `CanvasHost.resize()`. A `ResizeObserver` on `#canvas` asks for `device-pixel-content-box` and uses `devicePixelContentBoxSize`, the box in physical pixels as the browser snapped it: at 110 % or 125 % zoom the box is a fractional number of CSS pixels, so `CSS size * devicePixelRatio` can be a pixel off, and the compositor then resamples the whole canvas. Safari has no such box and keeps the multiplication. A box more than a pixel from `CSS size * devicePixelRatio` is not used (`deviceBoxAgrees`): under an emulated ratio (Playwright's `deviceScaleFactor`) Chromium and Firefox report CSS pixels there. A real ratio does not: Chromium with `--force-device-scale-factor` and Firefox 162 zoomed with Ctrl+Plus report device pixels.
- **One call passes it on**: `bespoke_resize(width, height, pixelWidth, pixelHeight, pixelRatio)` gives C++ the layout size in CSS pixels (which matches `MouseEvent.offsetX/offsetY` and every computation in `ModuleCanvas`), the exact backing store, and backing pixels per CSS pixel. It is called before `bespoke_init` too. Nothing in C++ asks the page for a size or a ratio.
- `canvas.width/height` are assigned only when they change, because assigning them clears the canvas. There is no `window.resize` listener: the observer sees every change of the box. A ratio change alone (another monitor) is caught by `matchMedia('(resolution: Xdppx)')`, re-armed for each new ratio.
- **Limit**: `bespoke_get_max_canvas_size()` is `maxTextureDimension2D` or the smaller of `GL_MAX_TEXTURE_SIZE` and `GL_MAX_RENDERBUFFER_SIZE`. A larger canvas is scaled down on both sides alike. The contexts clamp as well, for the time before the limit is known.
- **Render scale** (`src/renderScale.ts`, Settings > Advanced, `?scale=auto|1|1.5|2|native`, localStorage `bespokesynth.renderScale`): Auto follows the display, except on touch devices with a ratio of 3 or more, which get 2. A change applies at once.
- The renderer's projection is `backing size / pixelRatio`, so a unit is exactly `pixelRatio` backing pixels. Scissor rects are converted by `scissorToPixels` (`GpuContextUtils.h`) on both backends; WebGL2 only flips the row origin.
- Screenshots are `canvas.toDataURL()` on both backends, so their size is `canvas.width/height`. Headless Chrome defaults to `devicePixelRatio = 1`.
- `tests/e2e/pixel-exact.spec.ts` checks the backing size at 100 to 200 % against the box, or against `CSS size * ratio` where the box disagrees, which is every emulated ratio above 1. Playwright's Firefox applies an emulated ratio only on a viewport change, so a spec that relies on one sets the viewport after loading.

## Start-up

- **Pipelines are created asynchronously** (`wgpuDeviceCreateRenderPipelineAsync`). The six a frame cannot do without (`kBasicPipelines` in `WebGPURendererPipelines.cpp`: quads, solid fills, pixel text, dot grid, cable glow and core) come first, and init completes when they exist. The live scope's, the live spectrum's and the analyzer FFT's follow; until then their draws are recorded and skipped, and each arrival requests a redraw. One of those that fails counts as a GPU error; a basic one fails init. `getRenderStats().pendingPipelines` is 0 once all are there; screenshots and `waitForBespokeReady` wait for that.
- **Downloads run side by side.** The page carries `<link rel="preload">` for the UI module's `.js`, `.wasm` and `.data` (`scripts/wasm-preloads.cjs`), which otherwise start only once the bundle, and then the glue, has arrived. The addresses must equal the loader's, `?v=` hash included, or each file is downloaded twice; `host-layer.spec.ts` counts the requests. At 100 ms latency and 20 Mbit/s with a cold cache (Chromium, median of 7): ready after **2111 ms before, 1857 ms after**; the same build without the links takes 2101 ms.
- WebGL2 hands every program to the driver before it asks for the first link status, so a driver that compiles in parallel can.
- Navigation to first drawn frame, `?renderTest=1`, Chromium on SwiftShader (4 cores), median of 5 fresh browsers: WebGPU **807 ms before, 365 ms after** (all pipelines: 752 ms). WebGL2 (median of 6): 523 ms before, 561 ms after; the shaders do more work per edge.
- **Compatibility adapters**: when there is no core adapter, `WGPUFeatureLevel_Compatibility` is requested before the "WebGPU Unavailable" notice is shown. Such a device may allow no storage buffers in the fragment stage; then the live scope and spectrum and the FFT run on the CPU, as on WebGL2 (`analyzerFitsLimits`). Without them in the vertex stage, quads and cables are drawn instanced as on WebGL2 (`vertexFetchSupported`). `getRenderStats().compatibilityAdapter` says which one draws.

## Wide colour (`?color=`)

Off by default, WebGPU only. *Settings > Advanced > Colour range* offers it where the display has more than sRGB (`(color-gamut: p3)`, `(dynamic-range: high)`) and remembers the choice (localStorage `bespokesynth.color`, `src/colorMode.ts`); `?color=srgb|p3|hdr` wins over it. `p3` configures the canvas as display-p3, `hdr` as `rgba16float` display-p3 with extended tone mapping (`WGPUSurfaceColorManagement`). Ordinary colours go through `present()` in `render2d.wgsl`, which converts them so they look as before; cable glow, meters, lit LEDs and the clip light go through `present_vivid()`, which puts the same numbers on the wider primaries and, in HDR, lets the bright ones pass SDR white. The mode is a constant in the shader source (`OUTPUT_COLOR_MODE`), replaced when the module is created, so sRGB pays nothing. `captureScreenshot()` always returns an sRGB PNG, and baselines are taken in sRGB.

## WebGL2 context creation (`wasm/src/WebGL2Context.cpp`)

- The WebGL2 init path no longer pre-probes support before creating the real context. `initialize()` now does a single context creation pass, and `initializeWebGL2Renderer()` in `WasmBridgeInit.cpp` calls it directly. This avoids the previous two-context pattern that could fail in constrained/headless setups.
- A zero context handle means creation failed, not `EMSCRIPTEN_RESULT_SUCCESS`; errors describe the possible causes without asserting that WebGPU owns the canvas. Capability validation requires OpenGL ES 3 or newer, as required by WebGL2.
- `preserveDrawingBuffer` is configurable via `bespoke_set_webgl_preserve_drawing_buffer(int)` before `bespoke_init()`. The TypeScript shell enables it only for explicit `?renderer=webgl`/render-test screenshot flows; fallback-to-WebGL2 keeps it off to avoid the extra memory/bandwidth cost in normal runtime rendering.
- WebGL2 attributes are now explicit: `alpha = false` (opaque like the WebGPU surface; straight-alpha blending into an alpha buffer left colour > alpha and see-through PNGs), `antialias = false` (WebGPU has no MSAA either; strokes are anti-aliased in the shader, see [gpu-testing.md](gpu-testing.md#anti-aliasing)), `powerPreference` from the same low/high preference as WebGPU, and `failIfMajorPerformanceCaveat = false` for broader fallback compatibility.
- `resize()` takes the physical size and calls `glViewport()` with it. No WebGL extension is enabled: the renderer uses WebGL2 core only.

The standalone native boundary test can be run with
`clang++ -std=c++20 -Iwasm/include wasm/tests/test_gpu_context_utils.cpp -o gpu-context-test && ./gpu-context-test`
(remove the generated executable afterward). Browser integration coverage is in `tests/e2e/gpu-context.spec.ts`.

## Binary size

Recorded from a Release build (`wasm/build.sh Release`) on Emscripten 6.0.3; see the PR description for the before/after this change produced. Check current numbers with:

```sh
stat -c '%n %s bytes' wasm/dist/BespokeSynthWASM.wasm wasm/dist/BespokeSynthWASM.js
```
