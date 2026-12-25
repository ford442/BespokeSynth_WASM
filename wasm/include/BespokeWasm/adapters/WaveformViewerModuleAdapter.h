/**
 * BespokeSynth WASM - Waveform viewer adapter
 *
 * A triggered oscilloscope in the signal path. The trigger follows `freq`, or the last note
 * at the module's Notes input (until `freq` is changed again). Reference only:
 * Source/WaveformViewer.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      struct WaveformViewerParams
      {
         float freq = 220.0f;
         int length = 2048; // frames shown, the trigger search included
         float drawGain = 2.0f;
      };

      struct WaveformViewerState
      {
         float noteFrequency = 0.0f; // 0: trigger at `freq`
         float seenFreq = 0.0f;
         float sampleRate = 48000.0f;
      };

      class WaveformViewerModuleAdapter : public AdapterStorage<WaveformViewerParams, WaveformViewerState>
      {
      public:
         const char* typeId() const override { return "waveformviewer"; }
         const char* displayName() const override { return "Waveform Viewer"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioProcessor; }
         WasmTapKind tapKind() const override { return WasmTapKind::Audio; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         // The audio passes through untouched; the panel draws from the module's tap.
         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;

         /** Data: the trigger period in samples, a float. */
         void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const override;
      };
   } // namespace wasm
} // namespace bespoke
