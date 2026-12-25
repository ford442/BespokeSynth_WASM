/**
 * BespokeSynth WASM - Drum synth adapter
 *
 * Eight synthesized drums, played by notes 0-7: an oscillator swept from `freqmax` down to
 * `freqmin`, plus noise, each with its own decay, then an optional low-pass whose cutoff
 * sweeps too (off at a start of 10 kHz). No samples. The defaults are a small kit: kick,
 * snare, closed and open hat, two toms, clap and click. Reference only:
 * Source/DrumSynth.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/dsp/StealTail.h"
#include "BiquadFilter.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kDrumSynthPads = 8;

      struct DrumSynthPadParams
      {
         float vol;
         float noise;
         int type; // sine, saw, square, triangle
         float freqmax;
         float freqmin;
         float tonedecay; // ms
         float noisedecay;
         float freqdecay;
         float cutoffmax; // 10000: filter off
         float cutoffmin;
         float q;
         float filterdecay;
      };

      struct DrumSynthParams
      {
         float vol = 1.0f;
         DrumSynthPadParams pad[kDrumSynthPads] = {
            { 0.8f, 0.0f, 0, 150.0f, 40.0f, 300.0f, 40.0f, 120.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.6f, 0.7f, 3, 260.0f, 170.0f, 120.0f, 180.0f, 80.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.5f, 0.65f, 0, 0.0f, 0.0f, 1.0f, 45.0f, 1.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.45f, 0.65f, 0, 0.0f, 0.0f, 1.0f, 260.0f, 1.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.6f, 0.15f, 0, 180.0f, 75.0f, 300.0f, 60.0f, 250.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.6f, 0.15f, 0, 300.0f, 140.0f, 220.0f, 60.0f, 180.0f, 10000.0f, 10.0f, 0.707f, 200.0f },
            { 0.6f, 0.9f, 0, 0.0f, 0.0f, 1.0f, 130.0f, 1.0f, 5000.0f, 800.0f, 2.0f, 100.0f },
            { 0.4f, 0.0f, 2, 500.0f, 400.0f, 30.0f, 10.0f, 20.0f, 10000.0f, 10.0f, 0.707f, 50.0f }
         };
      };

      struct DrumSynthState
      {
         struct Voice
         {
            bool active = false;
            float velocity = 0.0f;
            int age = 0; // samples since the hit
            float phase = 0.0f; // cycles
            uint32_t noise = 0x9e3779b9u;
            BiquadFilter filter;
         };

         Voice voices[kDrumSynthPads];
         dsp::StealTail tail; // hits cut short by the pad's next one
      };

      class DrumSynthModuleAdapter : public AdapterStorage<DrumSynthParams, DrumSynthState>
      {
      public:
         const char* typeId() const override { return "drumsynth"; }
         const char* displayName() const override { return "Drum Synth"; }
         ModuleCategory category() const override { return ModuleCategory::Synth; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioSource; }
         // Notes are pad numbers.
         bool quantizesNotesToScale() const override { return false; }
         int outputChannelCount(const void* params, const WasmAudioProcessContext& context) const override;

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;

         /** A hit's envelope `seconds` after it: up over 1 ms, then down to 0 over `decayMs`. */
         static float envelope(float seconds, float decayMs);
      };
   } // namespace wasm
} // namespace bespoke
