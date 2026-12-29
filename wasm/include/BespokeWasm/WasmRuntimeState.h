#pragma once

#include "BespokeWasm/GpuContextUtils.h"
#include "BespokeWasm/InitPhase.h"
#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/RedrawGovernor.h"
#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/SDL2AudioBackend.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WebGL2Context.h"
#include "BespokeWasm/WebGPUContext.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bespoke::wasm
{
   // The sole owner of mutable WASM runtime state. Internal subsystems receive
   // this object through runtimeState(), avoiding cross-translation-unit globals.
   struct WasmRuntimeState
   {
      RendererBackendType rendererBackend = RendererBackendType::WebGPU;
      WebGLDebugMode webGLDebugMode = WebGLDebugMode::Normal;
      /** Stamps each WebGPU init attempt; async callbacks compare their token, never a raw pointer. */
      InitGeneration gpuInitGeneration;
      std::unique_ptr<WebGPUContext> context;
      std::unique_ptr<WebGL2Context> webGL2Context;
      std::unique_ptr<Renderer2D> renderer;
      /** bespoke_reinit_renderer(0) is under way: nothing is drawn until the new pipelines are ready. */
      bool rendererRestoring = false;
      std::unique_ptr<SDL2AudioBackend> audioBackend;
      std::unique_ptr<AudioGraphEngine> audioGraphEngine;
      std::unique_ptr<ModuleCanvas> canvas;
      std::string stateJsonBuffer;
      /** Backing store for the C strings the live-instrument getters return (valid until the next call). */
      std::string liveJsonBuffer;
      /** Backing store for bespoke_get_module_string. */
      std::string moduleStringBuffer;
      /** Hash of the sample the last import produced (bespoke_import_sample*). */
      std::string lastSampleHash;
      /** The last offline bounce as a WAV file, until the host frees it. */
      std::vector<uint8_t> offlineWav;
      /** Per-slot color overrides set from the host (bespoke_set_theme_color). */
      RuntimeTheme theme;
      std::string stateErrorMessage;
      std::string initErrorMessage;
      std::atomic<bool> audioCallbackActive{ false };
      /** When true, play/stop only toggles transport; JS owns the audio device (worklet). */
      bool externalAudioActive = false;
      float externalSampleRate = 44100.0f;
      /** Rate and block size SDL2 is asked for when it is opened (bespoke_enable_sdl_audio). */
      int sdlRequestedSampleRate = 44100;
      int sdlRequestedBufferSize = 512;
      /**
       * The canvas transport started (Space, the play button) while no output was open, and the host
       * was asked to start one (__bespoke_on_playback_requested). Reset when the transport stops.
       */
      bool playbackRequestSent = false;
      /** The AudioWorklet engine (a second WASM instance) plays the graph; ours stays idle. */
      bool remoteAudioActive = false;
      /** Worklet engine telemetry the host mirrors in once per frame (bespoke_set_remote_audio_status). */
      double remoteBeat = 0.0;
      float remoteOutputPeak[2]{ 0.0f, 0.0f };
      int oscillatorModuleId = -1;
      int gainModuleId = -1;
      /** The canvas as the host last measured it (bespoke_resize): layout size and backing store. */
      CanvasMetrics surface;
      InitPhase initPhase = InitPhase::NotStarted;
      float renderTime = 0.0f;
      /** The system asks for less motion: shader animation holds still. */
      bool reducedMotion = false;
      /** ModuleCanvas::CableActivity the user chose (0 Off, 1 Subtle, 2 Full); reduced motion overrides it to Off. */
      int cableActivity = 2;
      /** signalWatchGeneration() last handed to this module's own engine; -1 forces a resend. */
      int64_t localSignalWatchGeneration = -1;
      /** Whether a frame is drawn at all: idle patches draw nothing (bespoke_render_if_needed). */
      RedrawGovernor redraw;
      /** Adapter preference for the next WebGPU init: 0 = low power (default), 1 = high performance. */
      int gpuPowerPreference = 0;
      /** ?color=p3|hdr, for the next WebGPU init. */
      CanvasColorMode colorMode = CanvasColorMode::Srgb;
      /** ?gpuProfile=1: request timestamp-query at the next WebGPU init and time the frame's passes. */
      bool gpuProfiling = false;
      bool initialized = false;
      bool renderTestMode = false;
      int renderTestScene = 0; // 1 = canonical synth voice, 2 = drum bus, 3 = primitives, 4 = live cables and widgets
      bool fontTestVisible = false;
      bool webGLPreserveDrawingBuffer = false;
   };

   WasmRuntimeState& runtimeState();

   /** Rate the audio graph is processing at (the worklet's when JS owns the device). */
   int currentDeviceSampleRate();
   /** Tell SampleStore the current rate so loads that don't know it (bundled kit) match. */
   void syncSampleStoreRate();
   /**
    * After a patch swap: restart the engine's clock and module runtime state (note-offs for notes still
    * sounding on the MIDI output are queued first) and size state for the new graph. The engine keeps its
    * prepared block size and its MIDI-out capture setting, so the patch is audible straight away.
    */
   void resetAudioGraphEngineForPatch();
}
