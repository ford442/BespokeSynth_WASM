/**
 * BespokeSynth WASM - Oscillator source adapter
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/dsp/Envelope.h"
#include "BespokeWasm/dsp/StealTail.h"
#include "BespokeWasm/dsp/VoiceExpression.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kOscillatorVoiceCount = 8;
      constexpr int kOscillatorMaxUnison = 7;

      struct OscillatorParams
      {
         float frequency = 440.0f;
         float volume = 0.7f;
         int waveform = 0;
         dsp::ExpressionRouting expression;
         float pulseWidth = 0.5f; // part of the cycle the square is high
         int unison = 1; // oscillators per voice
         float detune = 10.0f; // cents from the note to the outermost unison oscillators
         float spread = 0.5f; // how far the unison oscillators are panned
      };

      struct OscillatorVoice
      {
         float phases[kOscillatorMaxUnison]{}; // radians, one per unison oscillator
         float frequency = 440.0f; // tuned pitch with the graph's bend, before the gesture's
         float velocity = 1.0f;
         int pitch = 60;
         dsp::VoiceExpression expression;
         dsp::VoiceToneFilter tone;
         /** Short ramps only; the shape of the note comes from a downstream envelope (adsr). */
         dsp::Envelope amp;
         bool gated = false;
         uint32_t age = 0;
      };

      struct OscillatorAdapterRuntimeState
      {
         OscillatorVoice voices[kOscillatorVoiceCount]{};
         dsp::StealTail tail;
         uint32_t ageCounter = 0;
         uint32_t noteSourceKey = 0;
         float freeRunPhases[kOscillatorMaxUnison]{};
         bool freeRunStarted = false;
         bool hasReceivedNote = false;
      };

      class OscillatorModuleAdapter : public AdapterStorage<OscillatorParams, OscillatorAdapterRuntimeState>
      {
      public:
         const char* typeId() const override { return "oscillator"; }
         const char* displayName() const override { return "Oscillator"; }
         ModuleCategory category() const override { return ModuleCategory::Synth; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioSource; }

         /** Stereo only for panned unison, so a single oscillator stays mono. */
         int outputChannelCount(const void* params, const WasmAudioProcessContext& context) const override;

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
