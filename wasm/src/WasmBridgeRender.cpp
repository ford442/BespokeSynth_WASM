/**
 * BespokeSynth WASM - Render C ABI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmBridge.h"
#include "BespokeWasm/WasmBridgeInternal.h"
#include "BespokeWasm/AudioRemote.h"
#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/PixelFont.h"
#include "BespokeWasm/SdfFont.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/WasmRuntimeState.h"

#if defined(BESPOKE_WASM_RENDER_TESTS)
#include "test_scenes/RenderTestScenes.h"
#include <algorithm>
#include <vector>
#endif

#include <atomic>
#include <cstdio>
#include <vector>
#include <emscripten.h>

using namespace bespoke::wasm;

// clang-format off
// The canvas transport started with no audio output open: the host picks a backend and starts it.
EM_JS(void, bespoke_js_on_playback_requested, (), {
   if (typeof window !== 'undefined' && window['__bespoke_on_playback_requested'])
      window['__bespoke_on_playback_requested']();
});
// clang-format on

namespace bespoke
{
   namespace wasm
   {
      std::atomic<uint32_t> gHostRenderCallCount{ 0 };
      std::atomic<uint32_t> gHostMouseDownCallCount{ 0 };
      float gFrameDeltaSeconds = 1.0f / 60.0f;

      void applyTransportToAudioDevice(bool playing)
      {
         auto& state = runtimeState();
         // A worklet backend owns the device then; bespoke_play makes the same check.
         if (state.externalAudioActive)
            return;
         if (state.audioBackend)
         {
            if (playing && !state.audioBackend->isRunning())
               state.audioBackend->start();
            else if (!playing && state.audioBackend->isRunning())
               state.audioBackend->stop();
         }
         else if (playing && !state.playbackRequestSent)
         {
            // Nothing opens an output at load, so a transport started on the canvas (Space, the
            // play button, MIDI start) has none yet: the host opens the right one, as for its Play button.
            state.playbackRequestSent = true;
            bespoke_js_on_playback_requested();
         }
         if (!playing)
            state.playbackRequestSent = false;
      }
   } // namespace wasm
} // namespace bespoke

static float fontTestBaselineFromTop(float topY, float textHeight)
{
   return topY + textHeight * kPixelFontBaselineRatio;
}

static void renderFontTestPanel()
{
   auto& state = runtimeState();
   if (!state.renderer)
      return;

   auto& renderer = *state.renderer;
   const float panelX = 16.0f;
   const float panelY = 52.0f;
   const float panelW = static_cast<float>(state.surface.width) - 32.0f;
   const float panelH = static_cast<float>(state.surface.height) - 84.0f;
   const float panelBottom = panelY + panelH;

   renderer.fillColor(Color(0.06f, 0.06f, 0.08f, 0.94f));
   renderer.roundedRect(panelX, panelY, panelW, panelH, 8.0f);
   renderer.fill();

   renderer.strokeColor(Color(0.35f, 0.35f, 0.42f, 1.0f));
   renderer.strokeWidth(1.0f);
   renderer.roundedRect(panelX, panelY, panelW, panelH, 8.0f);
   renderer.stroke();

   const char* kSharp = "C\xe2\x99\xaf";
   const char* kFlat = "B\xe2\x99\xad";
   char musicalLine[64];
   snprintf(musicalLine, sizeof(musicalLine), "Musical: %smaj  %smin  A#  Db", kSharp, kFlat);

   const char* rows[] = {
      "Font Test Panel",
      "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
      "abcdefghijklmnopqrstuvwxyz",
      "0123456789  !@#$%^&*()-_=+<>?/\\|~",
      "In Out Pitch Gate Cutoff Resonance",
      "440 Hz  -12 dB  50%  1.50x",
      musicalLine,
   };

   // The regression panel always exercises the 5x7 bitmap font, even when the
   // rest of the UI draws with the SDF atlas.
   renderer.fontFace(kPixelFontFaceName);
   renderer.fontSize(10.0f);
   const float glyphRowH = renderer.textHeight() + 4.0f;
   const int glyphRows = 6;
   const float glyphSectionH = 12.0f + static_cast<float>(glyphRows) * glyphRowH;

   float rowTop = panelY + 14.0f;
   for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
   {
      const float rowFont = (i == 0) ? 13.0f : 10.0f;
      renderer.fillColor(i == 0 ? UITheme::kTextValue : UITheme::kTextSecondary);
      renderer.fontSize(rowFont);
      const float rowH = renderer.textHeight() + 5.0f;
      if (rowTop + rowH + glyphSectionH > panelBottom)
         break;

      renderer.text(panelX + 12.0f, fontTestBaselineFromTop(rowTop, renderer.textHeight()), rows[i]);
      rowTop += rowH;
   }

   renderer.fillColor(UITheme::kTextSecondary);
   renderer.fontSize(10.0f);
   float gx = panelX + 12.0f;
   float gy = fontTestBaselineFromTop(rowTop + 8.0f, renderer.textHeight());
   for (int c = 32; c <= 126; ++c)
   {
      char ch[2] = { static_cast<char>(c), '\0' };
      const float advance = renderer.textWidth(ch) + 2.0f;
      renderer.text(gx, gy, ch);
      gx += advance;
      if (gx > panelX + panelW - 18.0f)
      {
         gx = panelX + 12.0f;
         const float nextTop = gy + glyphRowH - renderer.textHeight() * kPixelFontBaselineRatio;
         if (nextTop + glyphRowH > panelBottom)
            break;
         gy = fontTestBaselineFromTop(nextTop, renderer.textHeight());
      }
   }
   renderer.fontFace("");
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void bespoke_set_frame_delta(float deltaSeconds)
{
   if (deltaSeconds > 0.0f && deltaSeconds < 1.0f)
      gFrameDeltaSeconds = deltaSeconds;
}

EMSCRIPTEN_KEEPALIVE void bespoke_reset_host_counters(void)
{
   gHostRenderCallCount.store(0, std::memory_order_relaxed);
   runtimeState().redraw.resetCounters();
   gHostMouseDownCallCount.store(0, std::memory_order_relaxed);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_host_render_count(void)
{
   return static_cast<int>(gHostRenderCallCount.load(std::memory_order_relaxed));
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_host_mouse_down_count(void)
{
   return static_cast<int>(gHostMouseDownCallCount.load(std::memory_order_relaxed));
}

namespace
{
   // True when a frame can be drawn at all (initialized, a renderer, a live device).
   bool canDrawFrame()
   {
      auto& state = runtimeState();
      // Delivers any AllowProcessEvents WebGPU callbacks (init requests); device-lost and
      // error-scope callbacks are spontaneous and do not depend on this.
      if (state.context)
         state.context->processEvents();
      if (state.initPhase != InitPhase::FullyInitialized)
         return false;
      // While a lost renderer is rebuilt it exists before its pipelines do.
      if (!state.renderer || state.rendererRestoring)
         return false;
      if (state.context && state.context->isDeviceLost())
         return false;
      return true;
   }

   void drawFrame()
   {
      auto& state = runtimeState();
      gHostRenderCallCount.fetch_add(1, std::memory_order_relaxed);
      // Render-test scenes are regression fixtures: shader animation stays at t = 0 so frames compare pixel for pixel.
      if (!state.renderTestMode && !state.reducedMotion)
         state.renderTime += gFrameDeltaSeconds;
      const CanvasMetrics& surface = state.surface;
      // The frame starts cleared to kCanvasClearColor.
      state.renderer->beginFrame(surface.width, surface.height, surface.pixelRatio, state.renderTime);

#if defined(BESPOKE_WASM_RENDER_TESTS)
      if (state.renderTestScene == 3)
         drawPrimitivesTestScene(*state.renderer, static_cast<float>(surface.width), static_cast<float>(surface.height));
      else
#endif
      if (state.canvas)
      {
         // Engine-side peaks work for every backend (SDL, ring, worklet engine) and are measured pre-limit.
         state.canvas->setOutputMeter(takePlayingOutputPeak(0), takePlayingOutputPeak(1));
         state.canvas->render(*state.renderer, surface.width, surface.height);
      }

      if (state.fontTestVisible)
         renderFontTestPanel();

      state.renderer->endFrame();
      state.redraw.noteDrawn(emscripten_get_now());
   }

   // Every host frame, drawn or not: a panel may keep (and save) what it reads from its tap.
   void feedModuleTaps()
   {
      if (auto* canvas = runtimeState().canvas.get())
         canvas->feedTaps(playingTapBus());
   }

   // Live cables: the outputs the last frame drew go to the engine that plays, its taps come back.
   // The worklet engine's list travels through the host (bespoke_signal_watches); a render-test
   // scene feeds its own frozen taps.
   void feedSignalTaps()
   {
      auto& state = runtimeState();
      auto* canvas = state.canvas.get();
      if (!canvas || state.renderTestMode)
         return;
      const auto activity = state.reducedMotion ? ModuleCanvas::CableActivity::Off
                                                : static_cast<ModuleCanvas::CableActivity>(state.cableActivity);
      if (canvas->cableActivity() != activity)
         canvas->setCableActivity(activity);
      if (state.remoteAudioActive)
      {
         state.localSignalWatchGeneration = -1;
      }
      else if (state.audioGraphEngine)
      {
         const int64_t generation = canvas->signalWatchGeneration();
         if (generation != state.localSignalWatchGeneration)
         {
            const std::vector<SignalWatch> watches = canvas->signalWatches();
            state.audioGraphEngine->setSignalWatches(watches.data(), static_cast<int>(watches.size()));
            state.localSignalWatchGeneration = generation;
         }
      }
      canvas->feedSignals(playingSignalBus(), emscripten_get_now() / 1000.0);
   }

   // The three facts RedrawGovernor decides from; the canvas owns them.
   bool wantsFrame(double nowMs)
   {
      auto& state = runtimeState();
      const bool dirty = state.canvas ? state.canvas->needsRedraw() : false;
      const bool live = state.canvas ? state.canvas->hasLiveContent() : false;
      return state.redraw.shouldDraw(dirty, false, live, nowMs);
   }
}

EMSCRIPTEN_KEEPALIVE void bespoke_render(void)
{
   if (!canDrawFrame())
      return;
   feedModuleTaps();
   feedSignalTaps();
   drawFrame();
}

EMSCRIPTEN_KEEPALIVE int bespoke_render_if_needed(void)
{
   if (!canDrawFrame())
      return 0;
   auto& state = runtimeState();
   feedModuleTaps();
   feedSignalTaps();
   if (!wantsFrame(emscripten_get_now()))
   {
      state.redraw.noteSkipped();
      return 0;
   }
   drawFrame();
   return 1;
}

EMSCRIPTEN_KEEPALIVE int bespoke_needs_redraw(void)
{
   const auto& state = runtimeState();
   if (state.initPhase != InitPhase::FullyInitialized || !state.renderer)
      return 0;
   return wantsFrame(emscripten_get_now()) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_request_redraw(void)
{
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_live_redraw_hz(float hz)
{
   runtimeState().redraw.setLiveHz(hz);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_host_render_skip_count(void)
{
   return static_cast<int>(runtimeState().redraw.skippedCount());
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_reduced_motion(int enabled)
{
   runtimeState().reducedMotion = enabled != 0;
   requestRedraw();
}

/** Live cables: 0 Off, 1 Subtle, 2 Full (reduced motion shows Off whatever is set). */
EMSCRIPTEN_KEEPALIVE void bespoke_set_cable_activity(int activity)
{
   runtimeState().cableActivity = activity < 0 ? 0 : (activity > 2 ? 2 : activity);
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_cable_activity(void)
{
   const auto& state = runtimeState();
   return state.reducedMotion ? 0 : state.cableActivity;
}

/** Changes whenever the outputs the canvas wants watched do (bespoke_signal_watches). */
EMSCRIPTEN_KEEPALIVE int bespoke_signal_watch_generation(void)
{
   const auto& state = runtimeState();
   return state.canvas ? static_cast<int>(state.canvas->signalWatchGeneration()) : 0;
}

/** Writes up to `maxWatches` (moduleId, port) pairs to `out`; returns the number of watches. */
EMSCRIPTEN_KEEPALIVE int bespoke_signal_watches(int* out, int maxWatches)
{
   const auto& state = runtimeState();
   if (!state.canvas || !out || maxWatches <= 0)
      return 0;
   const std::vector<SignalWatch> watches = state.canvas->signalWatches();
   const int count = std::min(static_cast<int>(watches.size()), maxWatches);
   for (int i = 0; i < count; ++i)
   {
      out[i * 2] = watches[static_cast<size_t>(i)].moduleId;
      out[i * 2 + 1] = watches[static_cast<size_t>(i)].port;
   }
   return count;
}

/** Host, remote mode: where to copy the worklet engine's signal taps, and the most bytes they take. */
EMSCRIPTEN_KEEPALIVE unsigned char* bespoke_signal_mirror_ptr(void)
{
   return reinterpret_cast<unsigned char*>(&remoteSignalMirror());
}

EMSCRIPTEN_KEEPALIVE int bespoke_signal_bus_bytes(void)
{
   return static_cast<int>(sizeof(SignalTapBus));
}

/** How the last frame drew the cables from an output: 0 plain, 1 silent (thin and dim), 2 active. */
EMSCRIPTEN_KEEPALIVE int bespoke_get_cable_signal(int sourceModuleId, int sourcePort)
{
   const auto& state = runtimeState();
   return state.canvas ? static_cast<int>(state.canvas->cableSignal(sourceModuleId, sourcePort)) : 0;
}

EMSCRIPTEN_KEEPALIVE double bespoke_get_edit_generation(void)
{
   const auto& state = runtimeState();
   return state.canvas ? static_cast<double>(state.canvas->editGeneration()) : 0.0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_resize(int width, int height, int pixelWidth, int pixelHeight, float pixelRatio)
{
   auto& state = runtimeState();
   const CanvasMetrics previous = state.surface;
   state.surface = canvasMetrics(width, height, pixelWidth, pixelHeight, pixelRatio);
   const CanvasMetrics& surface = state.surface;

   if (state.context)
      state.context->resize(surface.pixelWidth, surface.pixelHeight);
   if (state.webGL2Context)
      state.webGL2Context->resize(surface.pixelWidth, surface.pixelHeight);
   requestRedraw(); // resizing clears the canvas

   if (surface.pixelWidth != previous.pixelWidth || surface.pixelHeight != previous.pixelHeight)
      printf("BespokeSynth WASM: Resized to %dx%d (%dx%d pixels)\n", surface.width, surface.height, surface.pixelWidth,
             surface.pixelHeight);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_max_canvas_size(void)
{
   const auto& state = runtimeState();
   if (state.webGL2Context)
      return state.webGL2Context->maxCanvasSize();
   return state.context ? state.context->maxCanvasSize() : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_render_test_mode(int scene)
{
   auto& state = runtimeState();
   state.renderTestMode = scene != 0;
   state.renderTestScene = scene;
   if (state.renderTestMode)
      state.renderTime = 0.0f;
   if (!state.canvas)
      return;

#if defined(BESPOKE_WASM_RENDER_TESTS)
   if (scene == 2)
      state.canvas->setupDrumRenderTestScene();
   else if (scene == 4)
      state.canvas->setupLiveRenderTestScene();
   else
      state.canvas->setupCanonicalRenderTestScene();
#else
   printf("WasmBridge: render-test scenes are not compiled in (BESPOKE_WASM_RENDER_TESTS=OFF)\n");
#endif
   state.oscillatorModuleId = state.canvas->findFirstModuleOfType("oscillator");
   state.gainModuleId = state.canvas->findFirstModuleOfType("gain");
   if (state.renderTestMode)
      state.fontTestVisible = false;
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_render_test_mode(void)
{
   const auto& state = runtimeState();
   return state.renderTestMode ? state.renderTestScene : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_font_test_visible(int visible)
{
   runtimeState().fontTestVisible = visible != 0;
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_font_test_visible(void)
{
   return runtimeState().fontTestVisible ? 1 : 0;
}

} // extern "C"
