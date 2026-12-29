# GPU shaders, testing and profiling

How the two renderers share one shader source, how CI checks their pixels on four browser
configurations, and how to time GPU passes. Context setup (adapter, limits, device loss, HiDPI) is
in [gpu-context.md](gpu-context.md); renderer selection and screenshots in
[webgl-fallback.md](webgl-fallback.md).

## One shader source

`wasm/shaders/render2d.wgsl` is the only hand-written 2D shader. WebGPU compiles it at runtime;
WebGL2 runs GLSL ES 3.00 generated from it.

| Step | What | Where |
|------|------|-------|
| Generate | `npm run gen:glsl` runs `tools/wgsl_to_glsl` (Rust, [naga](https://github.com/gfx-rs/wgpu/tree/trunk/naga) 31, pinned in `Cargo.lock`): one `.vert`/`.frag` per entry point plus `GlslReflection.inc` | `wasm/shaders/glsl/` (checked in) |
| Embed | `scripts/embed_shaders.cmake -DGLSL_DIR=...` writes `GlslSources.inc` (raw strings + a lookup table + the reflection rows) at build time, beside `WgslSources.inc` | `wasm/build/.../generated/` |
| Bind | `kRender2DBindings` in `Render2DShaders.h` says what each `@group/@binding` holds and which GL uniform-block binding or texture unit it maps to. `WebGPURendererPipelines.cpp` builds its bind group layout and bind group from it; `WebGL2Renderer.cpp` binds the generated block and sampler names (from `GlslReflection.inc`) to the same slots | `wasm/include/BespokeWasm/Render2DShaders.h` |
| Pick | `kBatchPipelineShaders` names the entry points of every `BatchPipeline`, `kVertexStreams` the attributes they read; both backends build one pipeline/program per row | same header |
| Check | CI's `glsl` job runs `npm run test:glsl` (`--check`): it regenerates in memory and fails if any file differs, is missing or is stale | `.github/workflows/wasm-ci.yml` |

After editing `render2d.wgsl`, run `npm run gen:glsl` and commit `wasm/shaders/glsl/` with it.
Needs a Rust toolchain (`cargo`); the first build fetches naga from crates.io.

Details:

- **Per entry point.** The generator keeps one entry point, compacts the module and drops
  constants that entry no longer references, so each file holds only what that shader uses.
- **No coordinate flip.** `WriterFlags::empty()`: naga's `ADJUST_COORDINATE_SPACE` would flip Y,
  but the vertex shader already maps pixels to clip space the way both backends expect.
- **Uniforms** become a std140 block (`Uniforms_block_0Vertex` / `...Fragment`) fed from one
  uniform buffer per frame (`FrameUniforms`, 32 bytes, the same bytes WebGPU uploads). The texture
  and sampler pair becomes one combined sampler (`_group_0_binding_2_fs`) on texture unit 0.
- **WebGPU-only entries.** `fs_live_waveform` and `fs_live_spectrum` read `var<storage>`, which
  GLSL ES 3.00 lacks, so no GLSL is generated for them; `WebGL2Renderer::createPrograms` leaves
  them out and `drawLiveWaveform`/`drawLiveSpectrum` fall back to the CPU path.
- **`#version 300 es` must be the first line**, so the "generated" banner comes after it.

### naga vs Tint

Both translate WGSL to GLSL ES. naga was chosen:

| | naga (`wgsl_to_glsl`) | Tint |
|-|-----------------------|------|
| Output | Readable: WGSL names kept (`offset`, `coverage`, `halfSize`), temporaries `_eN`; SDF and text shaders read like the source | Readable too, but needs a Dawn/Tint build to produce |
| Uniforms / bindings | Reflection gives block names per stage and the texture+sampler to combined-sampler mapping, written to `GlslReflection.inc` | Similar, through Tint's inspector |
| Install cost in CI | `cargo` is on GitHub's Ubuntu runners; a cold build of the tool takes about 25 s (crates cached by `Cargo.lock`) | Built as part of Dawn; we found no prebuilt package to install, so CI would build Dawn from source (CMake plus its third-party checkouts), many minutes and a large cache |

Size: when all 48 GL-expressible entry points existed (one vertex, 47 fragment; 31 now) the GLSL was
8.7 KB gzip as embedded source, against 3.7 KB for the old hand-written `WebGL2Shaders.cpp`. The release UI
`.wasm` grew 7.7 KB gzip (58 KB raw) over the whole change, profiler included.

## Browser projects in CI

`playwright.config.ts` defines four projects; `npm run test:e2e -- --project=<name>`:

| Project | Backend | Rasterizer | Specs |
|---------|---------|------------|-------|
| `chromium` | WebGL2 | ANGLE on SwiftShader GL | all |
| `chromium-webgpu` | WebGPU (and WebGL2 for comparisons) | Dawn on SwiftShader Vulkan | `basic`, `gpu-context`, `render-baselines`, `pixel-exact`, `runtime-safety`, `live-cables-perf` |
| `firefox` | WebGL2 | Mesa llvmpipe, **headed** under Xvfb | `basic`, `gpu-context`, `render-baselines`, `text-rendering` |
| `webkit` | WebGL2 | WebKitGTK | same as Firefox |

Each project's `metadata.renderer` is what `testRenderer()` (`tests/e2e/helpers.ts`) returns, so a
spec opens the backend its project is for; `PLAYWRIGHT_RENDERER` still overrides it.

### WebGPU on SwiftShader

```
--enable-unsafe-webgpu --use-webgpu-adapter=swiftshader
--enable-features=Vulkan --use-vulkan=swiftshader --use-angle=swiftshader
```

The last three matter. With another ANGLE backend (`--use-angle=vulkan`, or SwiftShader **GL**,
Chromium's headless default) the adapter and device come up, but the device is destroyed on the
first present and `getRendererBackend()` turns `webgl` after the device-lost fallback. A bare page
with no app code loses it the same way, so this is the browser's setup, not the renderer.
`--use-angle=swiftshader` without `--use-vulkan=swiftshader` loses it too. With both, WebGPU
presents and WebGL2 pages in the same project still work. The adapter offers `timestamp-query`; its
preferred canvas format is `rgba8unorm`.

The first test in `basic.spec.ts` presents a frame and fails, naming the backend it got, when the
project is not running on its own renderer. Read that failure before the ones after it.

### Firefox

Headless Firefox finds no GL driver in CI containers ("Exhausted GL driver options"), even with
`webgl.force-enabled` and Mesa installed. Headed under Xvfb it gets WebGL2 on llvmpipe, so CI runs

```bash
xvfb-run -a npm run test:e2e -- --project=firefox --headed
```

The audio specs are not run: they rely on Chromium's AudioWorklet/SharedArrayBuffer behaviour and
fake media devices.

### WebKit

Playwright's WebKitGTK runs the WebGL2 path headless once its system libraries are installed
(`npx playwright install --with-deps webkit`). It has no WebGPU, so only WebGL2 is covered. The
same spec subset as Firefox passes.

## Pixel baselines

`tests/e2e/render-baselines.spec.ts` captures `?renderTest=1` (synth voice), `?renderTest=2`
(drum bus), `?renderTest=3` (every widget at three sizes and fractional positions, cables, clip
rects; drawn by `drawPrimitivesTestScene`) and `?renderTest=4` (knob, selector and XY panels, playing,
with frozen signal taps: a loud and a quiet waveform, silent cables, a modulation dot and ring, a
note on its way, the hover scope) at 1280x720, DPR 1. Render-test scenes keep shader time at 0, so frames are
deterministic. Captures are `canvas.toDataURL()` right after `__bespoke.renderFrame()`.

- **Against a baseline**: `tests/fixtures/render-baseline-<webgl|webgpu|firefox-webgl|webkit-webgl>-scene<N>.png`.
  Firefox and WebKit have their own files because their page header lays out differently, which
  changes the canvas height. Limits: at most 0.1% of pixels more than 48 levels off, mean under 0.5.
- **WebGPU vs WebGL2** (`chromium-webgpu` only): the same scene on both backends, bottom 40 rows
  (the footer, anchored to a canvas of a different height) left out. Limits: at most 0.05% of pixels
  more than 24 levels off, mean under 0.05. Measured: mean 0.002, at most 12 levels on 0.015% of
  pixels, all on SDF edges where derivative precision differs. The same test pins the title bar
  colour on both backends (see [Colour](#colour)).
- `actual.png` is attached to every run: the way to a baseline for a browser you cannot run.
- Diff images are attached to failing tests (`baseline-diff.png`, `webgpu-vs-webgl-diff.png`).

A scene without a baseline writes one locally and fails in CI. Each test attaches its frame as
`actual.png`, so a browser that is not installed can take its baseline from the CI report.

Refresh after an intentional visual change, and look at the new PNGs before committing:

```bash
UPDATE_RENDER_BASELINES=1 npx playwright test tests/e2e/render-baselines.spec.ts --project=chromium --project=chromium-webgpu --project=webkit
```

```bash
UPDATE_RENDER_BASELINES=1 xvfb-run -a npx playwright test tests/e2e/render-baselines.spec.ts --project=firefox --headed
```

**Pixel-centre ties.** GL and WebGPU break the tie for an edge that passes exactly through a pixel
centre from opposite origins (bottom-left vs top-left), so a 1px line on an integer coordinate
lands one row apart on the two backends. The canvas title bar border was the only such case and
now sits on a half pixel (`ModuleCanvasRender.cpp`). A new hard edge on an integer coordinate shows
up in the cross-backend test as a full-strength row.

## Draw calls

Almost everything on the canvas is a quad: flat rects, rounded rects, circles, stroked paths, the
widgets of `ShaderKind` and SDF glyphs. A quad is one 40-byte `QuadInstance` (rect, four parameters,
colour, kind, turn) that the vertex shader expands into four corners, and the fragment shader switches
on its kind. Two pipelines draw them:

| Pipeline | Shader | Kinds |
|----------|--------|-------|
| `BatchPipeline::Quad` | `fs_quad` | rects, shapes, strokes, sliders, text: over 98 % of a patch's quads, all interleaved |
| `BatchPipeline::Widget` | `fs_widget` | the other widgets (knobs, toggles, LEDs, meters, ...), a few per panel |

Nothing is sorted: the painter's order is the order of the quads, and a new draw starts only where the
pipeline or the clip rect really changes. Cables, the dot grid, pixel text, polygon fills and the live
scope and spectrum keep pipelines of their own.

One frame of a stopped patch, the same on both backends (1280x720, ratio 1; playing in brackets):

| Patch | Draws before | Draws now | Upload before | Upload now |
|-------|--------------|-----------|---------------|------------|
| unison-pad | 243 | 25 | 366 KB | 46 KB |
| note-clips (16 modules) | 654 | 25 | 1204 KB | 157 KB |
| live-set (28 modules) | 876 (881) | 35 (33) | 1455 (1570) KB | 188 (199) KB |

`tests/e2e/draw-budget.spec.ts` counts both on live-set through the WebGL2 and WebGPU APIs and fails
at 60 draws or 300 KB. The counts are the same on a software renderer as on a GPU; frame times are not.

**How the corners are made.** WebGL2 draws an instanced strip of four vertices. WebGPU draws a plain
triangle list, six vertices a quad, and the `vs_*_fetch` entry points read the quad from a storage
buffer by `vertex_index`. The bytes, the order and the draw count are the same. Both choices were
measured on SwiftShader, the renderer of CI (live-set, GPU time of the main pass):

| WebGPU main pass | Time |
|------------------|------|
| One pipeline per widget, six vertices of 48 bytes each (before) | 21 ms |
| One shader for every kind, instanced | 225 ms |
| One shader for every kind, fetched | 172 ms |
| `fs_quad` and `fs_widget`, instanced | 108 ms |
| `fs_quad` and `fs_widget`, fetched (now) | 31 ms |

SwiftShader's Vulkan takes each instance for a draw of its own, about 20 us apiece, and four-vertex
instances are also a known slow path on some GPUs. On WebGL2 the difference is small (13 ms against
10 ms for 5000 quads), so it keeps the instanced path, which needs no data texture. A WebGPU
compatibility device without storage buffers in vertex shaders is drawn instanced too
(`WebGPUContext::vertexFetchSupported`, tested in `pixel-exact.spec.ts`).

- A new kind is a `KIND_*` constant with a `*_color(q)` function, a `case` in `fs_quad` or `fs_widget`,
  and a `ShaderKind` or `QuadKind` with the same value; `batchPipelineFor` names the pipeline
  (`tests/unit/shaderKinds.test.ts` checks that they agree). It belongs in `fs_quad` only when it comes
  in large numbers between text, because each kind there costs every glyph. Derivatives are taken once
  before the `switch`, because inside it control flow is not uniform; a branch that samples a texture
  uses `textureSampleLevel`.
- `frameUpload()` puts each stream at a multiple of its element's size, so the shader can index the
  whole buffer; replacing the buffer with a larger one also replaces the bind group.
- WebGL2 rotates three sets of buffers, so a frame never writes into one the GPU may still read.
  It has no first-instance argument, so it points the attributes at each draw's first instance.
- **Frame time** has to be compared on a real GPU: open live-set with `?renderer=webgpu&gpuProfile=1`,
  press Play and read `main2d.avgMs` ([below](#gpu-profiling-gpuprofile1)).

## Anti-aliasing

**Widgets.** `quad_vertex` draws every quad a pixel larger on each side and hands the shader the offset
from its middle in px. The shaders measure edges in px and turn them into coverage with the derivative helpers at
the top of `render2d.wgsl` (`pixel_size`, `edge_coverage`, `rounded_box_coverage`, `span_coverage`,
`line_coverage`), so an edge is one screen pixel wide at any zoom and DPR. A fixed `smoothstep` width in
uv is a blur on a large widget and a staircase on a small one; use it for shading only, never for an
edge. Corner radii are fractions of the short side.

**Cables.** `BatchedRenderer2D::drawCableStrip` builds one mitred strip per cable, one `CableSegment`
per piece; `at` is the distance along it and the signed distance across it in px, and `shape`
is (core half width, length, dash period). `WidgetPainter::drawCables` takes every visible cable at
once and the renderer draws the same segments twice, all glows and then all cores: two draw calls
for the scene. `CableCurve::segments()` picks the segment count from
the bend on screen (the chord stays within about 0.1 px), and hit testing walks the same segments. A
core thinner than a pixel is drawn a pixel wide and fainter.

Shader quads (text, SDF shapes, knobs, buttons, cables) compute their own edge coverage. Path
strokes (`Renderer2D::stroke`/`line`: knob value arcs and indicators, scope traces, filter and LFO
curves) were hard-edged triangles. Two fixes were compared at 1x DPR, WebGPU on SwiftShader,
`?renderTest=1`, main pass average from `?gpuProfile=1`:

| | Main pass | Strokes | Cost elsewhere |
|-|-----------|---------|----------------|
| Hard edges (before) | 11.8 ms | stair-stepped | - |
| 4x MSAA (multisampled target + resolve) | 29.1 ms | smooth | 4x colour target memory (about 11 MB at 1280x565, 4x that at DPR 2); WebGPU only, so WebGL2 would need its own MSAA path to stay comparable |
| Analytic `fs_aa_stroke` (kept) | 11.5 ms | smooth, indistinguishable from MSAA on the traces | none; both backends, through the generated GLSL |

(It is `stroke_color` in `fs_quad` now.) `BatchedRenderer2D::stroke` makes one quad per segment;
`quad_vertex` widens it by a 1px fringe and `stroke_color` turns the offset from the centre line into
coverage over the true pixel size (the gradient's
length, so diagonal strokes stay as sharp as axis-aligned ones). Wireframe debug mode, or a
backend without the pipeline, keeps the hard quads. `multisample.count` stays 1 and WebGL2 keeps
`antialias: false`. SwiftShader is a CPU rasterizer, so the absolute times are not a GPU's; the
ratio is the point.

## Small text

The SDF atlas is baked at 32 px per em. On a display with ratio 1 at 80 % zoom a label is about 10 px
high, and its strokes and the gaps between them are thinner than a pixel: one distance per pixel cannot
see them ("Voices" read like "Voloes"). `glyph_color` takes nine, in a 3x3 grid, and averages their
coverage. The options were compared as screenshots of the opening patch at 80 % zoom; the figure is the
rms difference in text pixels from a 64-sample reference, in levels of 255:

| | Ratio 1 | 1.25 | 1.5 | 2 | Cost |
|-|---------|------|-----|---|------|
| One sample (before) | 15.3 | 11.6 | 11.4 | 15.1 | - |
| Mipmaps | 30.2 | 29.8 | 31.3 | 33.4 | 1/3 more texture |
| Second atlas baked at 12 px | 13.9 | 16.5 | 22.6 | 38.9 | a second atlas file |
| Second atlas baked at 16 px | 14.0 | 15.4 | 19.0 | 25.5 | a second atlas file |
| 2x2 samples | 5.9 | 3.9 | 3.6 | 4.1 | 4 fetches per text pixel |
| **3x3 samples (kept)** | 3.0 | 2.0 | 1.7 | 1.8 | 9 fetches per text pixel |

A lower-resolution atlas or mipmap averages distances, which rounds the shapes off; it does not average
coverage.

`BatchedRenderer2D::text` also puts baselines on whole device pixels, so the feet of the letters are
sharp. While the user pans or zooms, module text keeps its exact place instead, or it would jump against
its panel; it snaps `ModuleCanvas::kViewSettleFrames` drawn frames after the last movement
(`Renderer2D::snapText`).

## Colour

Both backends write shader colours into an 8-bit **non-sRGB** target without conversion:

- WebGPU configures the surface with `navigator.gpu.getPreferredCanvasFormat()` (emdawnwebgpu
  lists it first in the surface capabilities: `bgra8unorm` on most desktops, `rgba8unorm` on
  SwiftShader and Android). The surface, its view and every pipeline's colour target use that one
  format (`WebGPUContext::getSwapChainFormat`). The spec never offers an `-srgb` canvas format.
- WebGL2's default framebuffer is `RGBA8` with no sRGB encode.

So a theme colour of 0.1 is stored as 26 on both, and blending happens in the same (sRGB-encoded)
space on both. The cross-backend test checks the title bar's `Color(0.1, 0.1, 0.12)` reads back as
`(26, 26, 31)` on each backend; an sRGB target would give about `(89, 89, 97)`.

## GPU profiling (`?gpuProfile=1`)

Opening the app with `?gpuProfile=1` on WebGPU:

1. requests the `timestamp-query` feature, only if `wgpuAdapterHasFeature` reports it (without the
   flag the device is requested with no features at all; `gpu-context.spec.ts` checks both);
2. `GpuPassTimer` (`wasm/src/GpuPassTimer.cpp`) writes timestamps at the beginning and end of the
   frame's render pass and of the analyzer's FFT compute pass, resolves the query set on the
   frame's last command encoder into one of three readback buffers, and maps it after submit;
3. the map callback records each pass that ran into `GpuPassTimingStats` (`GpuPassTiming.h`): last,
   exponential average (about 16 frames) and max, in ms.

Readbacks arrive a few frames late; a frame with all three buffers in flight is not timed. Only
drawn frames are timed (an idle patch draws none), and the FFT pass runs only while the docked
analyzer (the canvas **Analyzer** button) is open.

Read it from the HUD (bottom left) or the console:

```js
window.__bespoke.getGpuPassTimings();
// { state: 'active', main2d: { lastMs, avgMs, maxMs, samples }, analyzerFft: { ... } }
```

`state` is `'off'` without the flag and `'unsupported'` when the adapter has no
`timestamp-query` or the backend is WebGL2 (`EXT_disjoint_timer_query_webgl2` is rarely exposed).
The C API is `bespoke_set_gpu_profiling` (before init), `bespoke_get_gpu_profiling_state` and
`bespoke_get_gpu_pass_timing(pass, field)`.

Browsers quantize timestamps (Chrome to 100 µs unless WebGPU developer features are enabled), so
read the average. On SwiftShader the main pass of `?renderTest=1` takes about 10 ms and the FFT
pass about 2 ms.
