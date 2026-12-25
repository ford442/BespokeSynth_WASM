/**
 * BespokeSynth WASM - Multiband compressor adapter
 *
 * Splits the signal at `bands` log-spaced frequencies between the two splits with fourth-order
 * Linkwitz-Riley crossovers (two Butterworth sections of the shared Source/BiquadFilter), and
 * brings each band below the last split up towards full scale by the inverse of its peak (at
 * most 10x); what is above the last split passes. Reference only:
 * Source/MultibandCompressor.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BiquadFilter.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kMultibandMaxBands = 10;

      struct MultibandCompressorParams
      {
         float mix = 1.0f;
         int bands = 4;
         float fmin = 150.0f;
         float fmax = 7500.0f;
         float ringSeconds = 0.01f;
         float maxBand = 0.3f;
      };

      struct MultibandCompressorState
      {
         struct Crossover
         {
            BiquadFilter low[2];
            BiquadFilter high[2];
         };

         Crossover split[2][kMultibandMaxBands];
         float peak[2][kMultibandMaxBands]{};
         // What the crossovers were computed for.
         float sampleRate = 0.0f;
         float fmin = 0.0f;
         float fmax = 0.0f;
         int bands = 0;
      };

      class MultibandCompressorModuleAdapter
      : public AdapterStorage<MultibandCompressorParams, MultibandCompressorState>
      {
      public:
         const char* typeId() const override { return "multibandcompressor"; }
         const char* displayName() const override { return "Multiband Compressor"; }
         ModuleCategory category() const override { return ModuleCategory::AudioEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioProcessor; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;

         /** Upper edge of band `band` of `bands`, log spaced from just above fmin up to fmax. */
         static float splitFrequency(float fmin, float fmax, int bands, int band);
      };
   } // namespace wasm
} // namespace bespoke
