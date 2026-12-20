# Render scheduling and idle power

The page runs one `requestAnimationFrame` loop (`src/app/renderLoop.ts`). Each tick it calls `bespoke_render_if_needed()`, which draws only when something on the canvas can have changed. An idle patch makes no draw calls, so no GPU work and (with the transport stopped) almost no CPU.

## What makes a frame necessary

`ModuleCanvas::needsRedraw()` is true when:

- the canvas **revision** differs from the one the last frame drew. Every mutating `ModuleCanvas` method takes the default `Lock`, which bumps the revision and the edit generation; `const` methods and `render()` take `ReadLock`, which bumps neither. A method that was not converted costs an extra redraw, never a stale screen or a lost edit;
- the hover tooltip dwell (`kHoverDwellFrames`) is still pending.

`hasLiveContent()` is true while something on screen animates on its own: the docked analyzer with the transport playing, or any visible module whose `wantsLiveFrames(playing)` says so (`Output` while playing or while a meter or the clip light is up; `Input` while capturing). Live content redraws at `bespoke_set_live_redraw_hz` (default 30 Hz), not at the display rate.

`RedrawGovernor` (`wasm/include/BespokeWasm/RedrawGovernor.h`) combines dirty, animating and live into the draw decision. A skipped frame leaves the canvas image intact. Anything that invalidates the image without touching a module must call `requestRedraw()`: resize, theme change, renderer swap, device restore, a hidden tab becoming visible, init completing. The bridge functions that do these already do.

## Host side

- Hidden tab: rAF stops by itself; coming back requests a redraw.
- Off-screen canvas (`IntersectionObserver`): drawing is throttled to about 30 Hz and a redraw is forced on return.
- The frame delta handed to C++ is the time since the last *drawn* frame, capped at 0.1 s, so animations do not jump after an idle stretch.
- `FrameTimeMonitor` (`src/app/frameTime.ts`) keeps p50/p95/max over 120-frame windows. If p95 stays above 6 ms for three windows on the low-power GPU, it stores `high` in `localStorage['bespokesynth.gpu']` and tells the user it applies on the next load. The page never reloads itself.

## GPU power preference

`WebGPUContext::setHighPerformance` / `WebGL2Context::setHighPerformance` default to low power. `?gpu=high|low` or `localStorage['bespokesynth.gpu']` picks it; `bespoke_set_gpu_power_preference` is called before the renderer is created.

## Edit generation

`bespoke_get_edit_generation()` returns a counter bumped by every undoable command and every control write. Each canvas starts in its own 2^32-wide epoch, so a recreated canvas never repeats a value. `PatchSession` serializes only when it changed: the 1.5 s tick does no work on an untouched patch, `refreshState()` skips `getJson`, and the recovery write is skipped when generation and session key match the last write. `pagehide` still flushes.

## Counters and CI

`bespoke_get_host_render_count`, `bespoke_get_host_render_skip_count` and `window.__bespoke.getRenderStats()` expose draws, skips, frame times and `needsRedraw`. `tests/e2e/perf.spec.ts` loads `?renderTest=2`, idles 5 s (render calls per second under a ceiling, edit generation unchanged, no `AudioContext` yet), then plays 10 s and fails on any underrun. It writes `perf-e2e.json`; `scripts/collect_perf.py` merges that with the C++ 64-node benchmark line (`BESPOKE_PERF_JSON`, `test_engine_acceptance.cpp`) into `perf.json`, which CI uploads as the `perf` artifact on every run.
