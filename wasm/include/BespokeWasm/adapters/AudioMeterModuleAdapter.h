/**
 * BespokeSynth WASM - Audio meter adapter
 *
 * A stereo level meter in the signal path. Reference only: Source/AudioMeter.cpp is a
 * drawable module and is not compiled.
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
      struct AudioMeterParams
      {
         float maxLevel = 1.0f; // the level at the top of the meter
      };

      class AudioMeterModuleAdapter : public AdapterStorage<AudioMeterParams>
      {
      public:
         const char* typeId() const override { return "audiometer"; }
         const char* displayName() const override { return "Audio Meter"; }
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
      };
   } // namespace wasm
} // namespace bespoke
