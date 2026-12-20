#pragma once

/**
 * Shared helpers for WasmBridge*.cpp translation units. Not part of the C ABI.
 */

#include "BespokeWasm/WasmRuntimeState.h"

#include <atomic>
#include <cstdint>
#include <emscripten.h>

namespace bespoke
{
   namespace wasm
   {
      constexpr const char* kWasmVersion = "1.0.0-wasm";

      extern std::atomic<uint32_t> gHostRenderCallCount;
      extern std::atomic<uint32_t> gHostMouseDownCallCount;
      extern float gFrameDeltaSeconds;

      /**
       * Something a frame shows changed outside the canvas's own mutations (theme, resize, renderer
       * swap, a toggled overlay): the next bespoke_render_if_needed draws.
       */
      inline void requestRedraw()
      {
         auto& state = runtimeState();
         state.redraw.request();
         if (state.canvas)
            state.canvas->requestRedraw();
      }

      void reportInitProgress(const char* step, const char* detail);
      void reportInitComplete(int status);
      void wasmAudioCallback(const float* const* input, float* const* output,
                             int numInputChannels, int numOutputChannels, int numSamples);
      bool initializeAudioAndControls(int sampleRate, int bufferSize);
      /** Opens the SDL2 output on first use (the last-resort audio backend); true when it is open. */
      bool ensureSdlAudioBackend();
      /**
       * Follows the canvas transport with the SDL output (or asks the host to open one on the first
       * Play). Driven by ModuleCanvas::setTransportListener, not by the render loop.
       */
      void applyTransportToAudioDevice(bool playing);
   } // namespace wasm
} // namespace bespoke
