/**
 * BespokeSynth WASM - Init / lifecycle C ABI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ScriptNoteQueue.h"
#include "BespokeWasm/WasmBridge.h"
#include "BespokeWasm/WasmBridgeInternal.h"
#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/SdfFont.h"
#include "BespokeWasm/WebGPUContext.h"
#include "BespokeWasm/WebGL2Context.h"
#include "BespokeWasm/SDL2AudioBackend.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioRemote.h"
#include "BespokeWasm/ResourceLifetime.h"
#include "BespokeWasm/SampleStore.h"
#include "BespokeWasm/WasmAudioEngine.h"
#include "BespokeWasm/WasmRuntimeState.h"
#include "BespokeWasm/Theme.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <emscripten.h>

using namespace bespoke::wasm;

// clang-format off
EM_JS(void, bespoke_js_on_init_progress, (const char* step, const char* detail), {
   if (typeof window !== 'undefined' && window['__bespoke_on_init_progress'])
      window['__bespoke_on_init_progress'](UTF8ToString(step), UTF8ToString(detail));
});

EM_JS(void, bespoke_js_on_init_complete, (int status), {
   if (typeof window !== 'undefined' && window['__bespoke_on_init_complete'])
      window['__bespoke_on_init_complete'](status);
});

// emdawnwebgpu calls navigator.gpu.requestAdapter() unguarded; without WebGPU that throws
// out of bespoke_init instead of failing into the WebGL2 fallback.
EM_JS(int, bespoke_js_has_webgpu, (), {
   return (typeof navigator !== 'undefined' && navigator['gpu']) ? 1 : 0;
});

EM_JS(void, bespoke_js_on_canvas_notice, (const char* message), {
   if (typeof window !== 'undefined' && window['__bespoke_on_canvas_notice'])
      window['__bespoke_on_canvas_notice'](UTF8ToString(message));
});

// A note clicked or moved in the piano roll (src/app/notePreview.ts decides what plays it).
EM_JS(void, bespoke_js_on_note_preview, (int moduleId, int pitch, float velocity, int held), {
   if (typeof window !== 'undefined' && window['__bespoke_on_note_preview'])
      window['__bespoke_on_note_preview'](moduleId, pitch, velocity, held !== 0);
});

// A snapshot names samples that are not resident (evicted, then undo). The host reads the
// hashes (bespoke_take_missing_samples) and loads them from OPFS; deferred, since this runs
// inside a publish.
EM_JS(void, bespoke_js_on_samples_missing, (), {
   if (typeof window !== 'undefined' && window['__bespoke_on_samples_missing'])
      queueMicrotask(function() { window['__bespoke_on_samples_missing'](); });
});

// Closure can rename SDL2.audioContext, so expose a stable host-facing accessor.
EM_JS(void, bespoke_js_install_sdl_context_accessor, (), {
   Module['bespokeGetSdlAudioContext'] = function() {
      return Module['SDL2'] ? Module['SDL2'].audioContext || null : null;
   };
});
// clang-format on

namespace bespoke
{
   namespace wasm
   {
      void reportInitProgress(const char* step, const char* detail)
      {
         printf("[InitProgress] %s: %s\n", step, detail);
         bespoke_js_on_init_progress(step, detail);
      }

      void reportInitComplete(int status)
      {
         bespoke_js_on_init_complete(status);
      }

      void wasmAudioCallback(const float* const* input, float* const* output,
                             int numInputChannels, int numOutputChannels, int numSamples)
      {
         processWasmAudio(input, output, numInputChannels, numOutputChannels, numSamples);
      }

      bool ensureSdlAudioBackend()
      {
         auto& state = runtimeState();
         if (state.audioBackend)
            return true;
         printf("WasmBridge: Opening the SDL2 audio output...\n");
         auto backend = std::make_unique<SDL2AudioBackend>();
         if (!backend->initialize(state.sdlRequestedSampleRate, state.sdlRequestedBufferSize, 2, 0))
         {
            printf("BespokeSynth WASM: Failed to open the SDL2 audio output\n");
            return false;
         }
         backend->setCallback(wasmAudioCallback);
         state.audioBackend = std::move(backend);
         bespoke_js_install_sdl_context_accessor();
         // The device may run at another rate than the one asked for; samples follow it.
         syncSampleStoreRate();
         // A transport that was already playing has no change left to announce: start with it.
         if (state.canvas)
            applyTransportToAudioDevice(state.canvas->isTransportPlaying());
         return true;
      }

      bool initializeAudioAndControls(int sampleRate, int bufferSize)
      {
         auto& state = runtimeState();
         // No device is opened here. The host picks the output on Play: an AudioWorklet backend
         // when it can, SDL2 (bespoke_enable_sdl_audio) only as the last resort. Opening SDL2 at
         // load made Emscripten's SDL2 port create a deprecated ScriptProcessorNode and an
         // AudioContext on every page load, and reported an "opened device" no one had verified.
         state.sdlRequestedSampleRate = sampleRate;
         state.sdlRequestedBufferSize = bufferSize;
         state.playbackRequestSent = false;
         // Until a backend takes over, samples (the bundled kit loads below) decode at the rate the
         // host measured for the device; the sampler does not rate-convert.
         if (sampleRate > 0 && !state.externalAudioActive)
            state.externalSampleRate = static_cast<float>(sampleRate);
         printf("WasmBridge: Audio engine ready (output is opened on Play)\n");
         syncSampleStoreRate();
         state.initPhase = InitPhase::AudioReady;
         reportInitProgress("audio_ready", "Audio engine ready - output opens on Play");

         printf("WasmBridge: Creating modular canvas...\n");
         reportInitProgress("controls_init", "Creating modular canvas...");
         state.canvas = std::make_unique<ModuleCanvas>();
         // MIDI start/stop, scripts and undo change the transport without a frame: follow it here.
         state.canvas->setTransportListener([](bool playing)
                                            {
                                               applyTransportToAudioDevice(playing);
                                            });
         state.canvas->setNoticeListener([](const std::string& message)
                                         {
                                            bespoke_js_on_canvas_notice(message.c_str());
                                         });
         state.canvas->setNotePreviewListener([](int moduleId, int pitch, float velocity, bool held)
                                              {
                                                 bespoke_js_on_note_preview(moduleId, pitch, velocity, held ? 1 : 0);
                                              });
         state.audioGraphEngine = std::make_unique<AudioGraphEngine>();
         state.audioGraphEngine->prepareForBlock(std::max(bufferSize, 2048), 128, 32);
         prepareWasmAudioScratch(std::max(bufferSize, 2048));
         // Size engine runtime state on every publish (spawn/delete/undo), so
         // processBlock never grows an arena inside the audio callback. While the
         // AudioWorklet engine plays, it sizes its own state; ours stays idle.
         state.canvas->setSnapshotListener([](const AudioGraphSnapshot& graph)
                                           {
                                              if (audioRemoteActive())
                                                 notifyAudioGraphPublished();
                                              else if (auto* engine = runtimeState().audioGraphEngine.get())
                                                 engine->prepareRuntimeStates(graph);
                                              // No pthreads: the next block on this instance adopts `graph`
                                              // before it reads a param, so nothing older can be processed.
                                              // The worklet drops its copies when the host relays evictions.
                                              collectUnusedResources(graph.generation);
                                              if (SampleStore::instance().hasMissing())
                                                 bespoke_js_on_samples_missing();
                                           });
         // Our own engine takes a new clip over with its next block; the worklet's has to be sent it.
         state.canvas->setNoteClipListener([](const AudioGraphSnapshot&, int moduleId)
                                           {
                                              if (audioRemoteActive())
                                                 notifyNoteClipChanged(moduleId);
                                           });
         // Knob drags, MIDI CC and transport edits skip the publish: one queued change each.
         state.canvas->setParamSink([](const ParamChange& change)
                                    {
                                       return queueParamChange(change);
                                    });

         const int oscId = state.canvas->createModule("oscillator", 100, 150);
         const int filterId = state.canvas->createModule("filter", 300, 155);
         const int gainId = state.canvas->createModule("gain", 500, 160);
         const int lfoId = state.canvas->createModule("lfo", 100, 310);
         const int outputId = state.canvas->createModule("output", 680, 170);
         state.oscillatorModuleId = oscId;
         state.gainModuleId = gainId;

         if (oscId > 0 && filterId > 0 && gainId > 0 && lfoId > 0 && outputId > 0)
         {
            state.canvas->connectModules(oscId, 0, filterId, 0);
            state.canvas->connectModules(filterId, 0, gainId, 0);
            state.canvas->connectModules(gainId, 0, outputId, 0);
            state.canvas->connectModules(lfoId, 0, filterId, 1);

            // Control values are in real units (frequency/cutoff in Hz), not 0-1.
            if (auto* osc = state.canvas->getModule(oscId))
            {
               osc->setControlValue("frequency", 440.0f);
               osc->setControlValue("volume", 0.7f);
            }
            if (auto* filter = state.canvas->getModule(filterId))
            {
               filter->setControlValue("cutoff", 1000.0f);
               filter->setControlValue("resonance", 0.55f);
            }
            if (auto* gain = state.canvas->getModule(gainId))
               gain->setControlValue("gain", 0.7f);
            if (auto* lfo = state.canvas->getModule(lfoId))
            {
               lfo->setControlValue("rate", 2.0f);
               lfo->setControlValue("depth", 0.35f);
            }
         }

         // The default patch is the starting point, not an undoable edit.
         state.canvas->clearUndoHistory();

         state.initPhase = InitPhase::FullyInitialized;
         state.initialized = true;
         state.redraw.request();
         reportInitProgress("init_complete", "All subsystems ready");
         printf("BespokeSynth WASM: Initialization complete - all subsystems ready\n");
         return true;
      }
   } // namespace wasm
} // namespace bespoke

/** Context + renderer on #canvas; leaves initPhase alone so a recovery can reuse it. */
static bool createWebGL2RendererOnCanvas(std::string& error)
{
   auto& state = runtimeState();
   state.webGL2Context = std::make_unique<WebGL2Context>();
   WebGL2Context::setPreserveDrawingBuffer(state.webGLPreserveDrawingBuffer);
   WebGL2Context::setHighPerformance(state.gpuPowerPreference == 1);
   if (!state.webGL2Context->initialize("#canvas"))
   {
      error = WebGL2Context::getLastError();
      if (error.empty())
         error = "WebGL2 context creation failed";
      state.webGL2Context.reset();
      return false;
   }
   state.webGL2Context->resize(state.surface.pixelWidth, state.surface.pixelHeight);

   auto glRenderer = createWebGL2Renderer(*state.webGL2Context);
   glRenderer->setDebugMode(state.webGLDebugMode);
   if (!glRenderer->initialize())
   {
      error = "WebGL2 renderer initialization failed — shader compilation error";
      // The renderer's destructor issues glDelete* calls: it must go before its context.
      bespoke::wasm::releaseRendererThenContext(glRenderer, state.webGL2Context);
      return false;
   }
   state.renderer = std::move(glRenderer);
   return true;
}

static bool initializeWebGL2Renderer(int sampleRate, int bufferSize)
{
   auto& state = runtimeState();
   state.initPhase = InitPhase::ContextRequested;
   reportInitProgress("webgl_requested", "Creating WebGL2 context on #canvas");

   std::string error;
   if (!createWebGL2RendererOnCanvas(error))
   {
      state.initPhase = InitPhase::Failed;
      state.initErrorMessage = error;
      reportInitProgress(state.webGL2Context ? "renderer_failed" : "webgl_failed", error.c_str());
      return false;
   }
   state.initPhase = InitPhase::ContextReady;

   const auto& caps = state.webGL2Context->getCapabilities();
   char readyDetail[256];
   snprintf(readyDetail, sizeof(readyDetail),
            "WebGL2 context ready (maxTexture=%d, VAO=%s, instancing=%s)",
            caps.maxTextureSize,
            caps.vertexArrayObject ? "yes" : "no",
            caps.instancedArrays ? "yes" : "no");
   reportInitProgress("webgl_ready", readyDetail);

   state.initPhase = InitPhase::RendererReady;
   reportInitProgress("renderer_ready", "WebGL2 renderer ready");
   return initializeAudioAndControls(sampleRate, bufferSize);
}

namespace
{
   /** The two halves of "the renderer works": its resources (error scopes) and its basic pipelines. */
   struct RendererCheck
   {
      int remaining = 2;
      bool ok = true;
      std::string error;
   };

   /** How far a WebGPU start got when it ended: the statuses of __bespoke_on_init_complete. */
   constexpr int kWebGPUReady = 0;
   constexpr int kNoWebGPUDevice = -1;
   constexpr int kNoWebGPURenderer = -2;
   using WebGPUDone = std::function<void(int status, const std::string& error)>;

   /** Second half of startWebGPU: the device is there, `done` runs once the pipelines are (or are not). */
   void startWebGPURenderer(uint64_t generation, WebGPUDone done)
   {
      auto& state = runtimeState();
      // WGSL and resource errors arrive through error scopes, pipeline errors through each
      // pipeline's own callback; without both a bad shader leaves a black canvas.
      const auto check = std::make_shared<RendererCheck>();
      const auto finish = [check, generation, done = std::move(done)](bool ok, const std::string& error)
      {
         auto& state = runtimeState();
         if (!state.gpuInitGeneration.isCurrent(generation))
            return;
         check->ok = check->ok && ok;
         if (check->error.empty())
            check->error = error;
         if (--check->remaining > 0)
            return;
         // A lost device still hands out pipelines, and reports no error for them.
         if (check->ok && state.context->isDeviceLost())
         {
            check->ok = false;
            check->error = "the GPU device was lost";
         }
         if (!check->ok)
            state.renderer.reset();
         done(check->ok ? kWebGPUReady : kNoWebGPURenderer, check->error);
      };
      state.context->pushErrorScopes();
      state.renderer = createWebGPURenderer(*state.context);
      const bool created = state.renderer->initialize();
      state.context->popErrorScopes([finish, created](bool ok, const std::string& error)
                                    {
                                       finish(created && ok, error);
                                    });
      state.renderer->whenReady(finish, []
                                {
                                   requestRedraw();
                                });
   }

   /**
    * Asks for an adapter, device and surface on #canvas. `onDevice` runs when they are there (and
    * goes on with startWebGPURenderer) or are not. False when nothing was started.
    */
   bool startWebGPUContext(std::function<void(bool ok, uint64_t generation)> onDevice)
   {
      auto& state = runtimeState();
      state.context = std::make_unique<WebGPUContext>();
      state.context->setHighPerformance(state.gpuPowerPreference == 1);
      state.context->setGpuProfiling(state.gpuProfiling);
      state.context->setColorMode(state.colorMode);
      state.context->resize(state.surface.pixelWidth, state.surface.pixelHeight);

      const uint64_t generation = state.gpuInitGeneration.begin();
      return state.context->initializeAsync("#canvas", [generation, onDevice = std::move(onDevice)](bool ok)
                                            {
                                               // Not when it was shut down (or retried) meanwhile.
                                               if (runtimeState().gpuInitGeneration.isCurrent(generation))
                                                  onDevice(ok, generation);
                                            });
   }

   void onInitialWebGPURenderer(int status, const std::string& error, int sampleRate, int bufferSize)
   {
      auto& state = runtimeState();
      if (status != kWebGPUReady)
      {
         printf("BespokeSynth WASM: WebGPU pipeline creation failed: %s\n", error.c_str());
         state.initPhase = InitPhase::Failed;
         state.initErrorMessage = "Shader pipeline creation failed";
         if (!error.empty())
            state.initErrorMessage += ": " + error;
         reportInitProgress("renderer_failed", state.initErrorMessage.c_str());
         reportInitComplete(status);
         return;
      }

      reportInitProgress("renderer_ready", "Basic shader pipelines compiled");
      state.initPhase = InitPhase::RendererReady;
      reportInitComplete(initializeAudioAndControls(sampleRate, bufferSize) ? 0 : -3);
   }

   void onInitialWebGPUDevice(bool ok, uint64_t generation, int sampleRate, int bufferSize)
   {
      auto& state = runtimeState();
      if (!ok)
      {
         printf("BespokeSynth WASM: Failed to initialize WebGPU\n");
         reportInitProgress("webgpu_failed", "WebGPU initialization failed - browser may not support WebGPU");
         state.initPhase = InitPhase::Failed;
         state.initErrorMessage = "WebGPU initialization failed";
         reportInitComplete(kNoWebGPUDevice);
         return;
      }

      printf("WasmBridge: WebGPU context ready, proceeding with remaining initialization\n");
      state.initPhase = InitPhase::ContextReady;
      reportInitProgress("webgpu_ready", "GPU adapter and device acquired successfully");
      reportInitProgress("renderer_init", "Creating shader pipelines...");
      startWebGPURenderer(generation, [sampleRate, bufferSize](int status, const std::string& error)
                          {
                             onInitialWebGPURenderer(status, error, sampleRate, bufferSize);
                          });
   }

   /** The end of a bespoke_reinit_renderer(0): the patch was never touched, only the drawing stood still. */
   void finishRendererRestore(int status, const std::string& error)
   {
      auto& state = runtimeState();
      state.rendererRestoring = false;
      if (status == kWebGPUReady)
         state.redraw.request(); // a fresh canvas context starts blank
      else
         printf("BespokeSynth WASM: WebGPU could not be restored: %s\n", error.c_str());
      reportInitComplete(status);
   }
} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE int bespoke_init(int width, int height, int sampleRate, int bufferSize)
{
   auto& state = runtimeState();
   printf("BespokeSynth WASM: Initializing (%dx%d, %dHz, %d samples, backend=%d)\n",
          width, height, sampleRate, bufferSize, static_cast<int>(state.rendererBackend));
   reportInitProgress("init_start", "Beginning initialization");

   if (state.initPhase != InitPhase::NotStarted)
   {
      printf("BespokeSynth WASM: Already initialized or in progress (state=%d)\n", legacyInitState(state.initPhase, state.rendererBackend));
      return state.initPhase == InitPhase::FullyInitialized ? 0 : 1;
   }

   // The host measures the canvas and calls bespoke_resize first; without that, one backing pixel
   // per layout pixel.
   if (state.surface.width != width || state.surface.height != height)
      state.surface = canvasMetrics(width, height, width, height, 1.0f);

   if (state.rendererBackend == RendererBackendType::WebGL2)
   {
      if (!initializeWebGL2Renderer(sampleRate, bufferSize))
         return -5;
      reportInitComplete(0);
      return 0;
   }

   if (!bespoke_js_has_webgpu())
   {
      printf("BespokeSynth WASM: navigator.gpu is unavailable\n");
      reportInitProgress("webgpu_start_failed", "WebGPU is not available in this browser");
      state.initPhase = InitPhase::Failed;
      state.initErrorMessage = "WebGPU is not available in this browser (navigator.gpu is missing)";
      return -4;
   }

   state.initPhase = InitPhase::ContextRequested;
   reportInitProgress("webgpu_requested", "Creating WebGPU instance and surface");

   printf("WasmBridge: starting async WebGPU initialization (selector=#canvas)\n");
   const bool started = startWebGPUContext([sampleRate, bufferSize](bool ok, uint64_t generation)
                                           {
                                              onInitialWebGPUDevice(ok, generation, sampleRate, bufferSize);
                                           });

   if (!started)
   {
      printf("BespokeSynth WASM: Failed to start WebGPU initialization\n");
      reportInitProgress("webgpu_start_failed", "Failed to start WebGPU initialization");
      state.initPhase = InitPhase::Failed;
      state.initErrorMessage = "Failed to start async WebGPU initialization";
      return -4;
   }

   return 1;
}

/**
 * Rebuilds the renderer on a fresh #canvas after its device or context was lost; the patch, audio and
 * undo history stay as they are. WebGL2 (1) answers at once: 0 or a negative error. WebGPU (0) returns
 * 1 and reports through __bespoke_on_init_complete, with bespoke_process_events pumped until then.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_reinit_renderer(int backend)
{
   auto& state = runtimeState();
   if ((backend != 0 && backend != 1) || state.initPhase != InitPhase::FullyInitialized)
      return -1;
   if (backend == 0 && !bespoke_js_has_webgpu())
      return -4;

   printf("BespokeSynth WASM: Re-initializing the renderer on %s\n", backend == 1 ? "WebGL2" : "WebGPU");
   // Renderers hold a reference to their context: release them first.
   state.gpuInitGeneration.invalidate();
   state.renderer.reset();
   state.context.reset();
   state.webGL2Context.reset();
   state.rendererBackend = backend == 1 ? RendererBackendType::WebGL2 : RendererBackendType::WebGPU;

   if (backend == 0)
   {
      state.rendererRestoring = true;
      const bool started = startWebGPUContext([](bool ok, uint64_t generation)
                                              {
                                                 if (ok)
                                                    startWebGPURenderer(generation, finishRendererRestore);
                                                 else
                                                    finishRendererRestore(kNoWebGPUDevice, "no adapter or device");
                                              });
      if (started)
         return 1;
      state.rendererRestoring = false;
      return -4;
   }

   state.rendererRestoring = false; // a WebGPU attempt still running was given up on
   state.redraw.request(); // a fresh canvas context starts blank
   std::string error;
   if (!createWebGL2RendererOnCanvas(error))
   {
      state.initErrorMessage = error;
      printf("BespokeSynth WASM: Renderer re-initialization failed: %s\n", error.c_str());
      return -5;
   }
   return 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_process_events(void)
{
   if (runtimeState().context)
      runtimeState().context->processEvents();
}

EMSCRIPTEN_KEEPALIVE void bespoke_shutdown(void)
{
   auto& state = runtimeState();
   printf("BespokeSynth WASM: Shutting down\n");

   if (state.audioBackend)
   {
      state.audioBackend->stop();
      state.audioBackend->shutdown();
      state.audioBackend.reset();
   }

   for (int i = 0; i < 10 && state.audioCallbackActive.load(); ++i)
   {
   }

   state.canvas.reset();
   state.audioGraphEngine.reset();
   resetScriptNoteQueues();
   state.gpuInitGeneration.invalidate();
   state.renderer.reset();
   state.context.reset();
   state.webGL2Context.reset();

   state.initialized = false;
   state.initPhase = InitPhase::NotStarted;
   state.initErrorMessage.clear();

   printf("BespokeSynth WASM: Shutdown complete\n");
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_init_state(void)
{
   const auto& state = runtimeState();
   return legacyInitState(state.initPhase, state.rendererBackend);
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_init_error(void)
{
   return runtimeState().initErrorMessage.c_str();
}

EMSCRIPTEN_KEEPALIVE int bespoke_is_fully_initialized(void)
{
   return (runtimeState().initPhase == InitPhase::FullyInitialized) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_theme_color(int colorId, float r, float g, float b, float a)
{
   auto id = static_cast<ThemeColorId>(colorId);
   runtimeState().theme.setColor(id, Color(r, g, b, a));
   requestRedraw();
}

/** 0 Dark, 1 Classic Bespoke, 2 High contrast; slots set with bespoke_set_theme_color stay on top. */
EMSCRIPTEN_KEEPALIVE void bespoke_set_theme(int preset)
{
   const bool known = preset >= 0 && preset < static_cast<int>(ThemePreset::Count);
   runtimeState().theme.setPreset(known ? static_cast<ThemePreset>(preset) : ThemePreset::Dark);
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_theme(void)
{
   return static_cast<int>(runtimeState().theme.preset);
}

EMSCRIPTEN_KEEPALIVE void bespoke_reset_theme(void)
{
   runtimeState().theme.reset();
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_gpu_power_preference(int preference)
{
   auto& state = runtimeState();
   // Read when an adapter or context is requested: effective at init, or at the next bespoke_reinit_renderer.
   state.gpuPowerPreference = preference == 1 ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_gpu_power_preference(void)
{
   return runtimeState().gpuPowerPreference;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_color_mode(int mode)
{
   // Read when the WebGPU surface and pipelines are created.
   runtimeState().colorMode = mode == 1   ? CanvasColorMode::DisplayP3
                              : mode == 2 ? CanvasColorMode::ExtendedP3
                                          : CanvasColorMode::Srgb;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_color_mode(void)
{
   const auto& state = runtimeState();
   return state.rendererBackend == RendererBackendType::WebGPU ? static_cast<int>(state.colorMode) : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_pending_pipeline_count(void)
{
   const auto& state = runtimeState();
   return state.renderer ? state.renderer->pendingPipelines() : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_uses_compatibility_adapter(void)
{
   const auto& state = runtimeState();
   return state.context && state.context->usesCompatibilityAdapter() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_gpu_profiling(int enabled)
{
   // Read when the WebGPU device is requested: effective at init, or at the next bespoke_reinit_renderer.
   runtimeState().gpuProfiling = enabled != 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_gpu_profiling_state(void)
{
   const auto& state = runtimeState();
   if (state.rendererBackend == RendererBackendType::WebGPU && state.context)
      return static_cast<int>(state.context->gpuProfilingState());
   // WebGL2 has no portable GPU timer (EXT_disjoint_timer_query_webgl2 is rarely exposed).
   return static_cast<int>(state.gpuProfiling ? bespoke::wasm::GpuProfilingState::Unsupported
                                              : bespoke::wasm::GpuProfilingState::Off);
}

EMSCRIPTEN_KEEPALIVE double bespoke_get_gpu_pass_timing(int pass, int field)
{
   const auto& state = runtimeState();
   if (state.rendererBackend != RendererBackendType::WebGPU || !state.context)
      return bespoke::wasm::gpuPassStatField(bespoke::wasm::GpuPassTimingStats{}, pass, field);
   return bespoke::wasm::gpuPassStatField(state.context->passTimer().stats(), pass, field);
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_renderer_backend(int backend)
{
   auto& state = runtimeState();
   if (state.initPhase == InitPhase::NotStarted)
      state.rendererBackend = (backend == 1) ? RendererBackendType::WebGL2 : RendererBackendType::WebGPU;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_font_mode(int mode)
{
   if (runtimeState().initPhase == InitPhase::NotStarted)
      setUiFontMode(mode == 1 ? UiFontMode::Pixel : UiFontMode::Sdf);
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_font_mode(void)
{
   return useSdfTextForFace(nullptr) ? 0 : 1;
}

EMSCRIPTEN_KEEPALIVE int bespoke_is_webgl2_supported(void)
{
   return WebGL2Context::probeSupport("#canvas") ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_webgl2_error(void)
{
   return WebGL2Context::getLastError();
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_webgl_preserve_drawing_buffer(int enabled)
{
   auto& state = runtimeState();
   if (state.initPhase == InitPhase::NotStarted)
      state.webGLPreserveDrawingBuffer = enabled != 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_renderer_backend(void)
{
   return static_cast<int>(runtimeState().rendererBackend);
}

EMSCRIPTEN_KEEPALIVE double bespoke_get_gpu_uncaptured_error_count(void)
{
   const auto& context = runtimeState().context;
   return context ? static_cast<double>(context->getUncapturedErrorCount()) : 0.0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_webgl_debug_mode(int mode)
{
   auto& state = runtimeState();
   state.webGLDebugMode = static_cast<WebGLDebugMode>(mode);
   if (state.renderer)
      state.renderer->setDebugMode(state.webGLDebugMode);
   requestRedraw();
}

EMSCRIPTEN_KEEPALIVE int bespoke_get_webgl_debug_mode(void)
{
   return static_cast<int>(runtimeState().webGLDebugMode);
}

} // extern "C"
