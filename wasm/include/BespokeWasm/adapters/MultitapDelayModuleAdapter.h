/**
 * BespokeSynth WASM - Multitap delay adapter
 *
 * Four taps into one delay line per channel, each with its own time, level and feedback. A
 * tap's pan places its feedback only (the desktop behaviour). Times reach 5 seconds; a change
 * glides over one block. Reference only: Source/MultitapDelay.cpp is a drawable module and is
 * not compiled.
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
      constexpr int kMultitapTaps = 4;

      struct MultitapTapParams
      {
         float delayMs = 250.0f;
         float gain = 0.0f;
         float feedback = 0.0f;
         float pan = 0.0f; // -1 .. 1, for the feedback
      };

      struct MultitapDelayParams
      {
         float dry = 1.0f;
         MultitapTapParams tap[kMultitapTaps] = {
            { 125.0f, 0.5f }, { 250.0f, 0.35f }, { 375.0f, 0.25f }, { 500.0f, 0.0f }
         };
      };

      struct MultitapDelayState
      {
         static constexpr int kMaxSamples = 240000; // 5 s at 48 kHz

         int writeIndex = 0;
         float delay[kMultitapTaps]{}; // samples, where the last block ended (0: not started)
         float lines[2][kMaxSamples]{};
      };

      class MultitapDelayModuleAdapter : public AdapterStorage<MultitapDelayParams, MultitapDelayState>
      {
      public:
         const char* typeId() const override { return "multitapdelay"; }
         const char* displayName() const override { return "Multitap Delay"; }
         ModuleCategory category() const override { return ModuleCategory::AudioEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioProcessor; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;
      };
   } // namespace wasm
} // namespace bespoke
