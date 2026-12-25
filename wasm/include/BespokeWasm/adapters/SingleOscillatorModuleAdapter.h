/**
 * BespokeSynth WASM - Single oscillator synth adapter
 *
 * The desktop's polyphonic one-oscillator synth ("oscillator" there): up to eight voices,
 * each with up to eight unison oscillators, pulse width, shuffle, soften, hard sync, an
 * amp ADSR and a low-pass with its own ADSR. Hard sync restarts the slave once per note
 * cycle. Reference only: Source/SingleOscillator*.cpp are drawable / voice classes tied to
 * the desktop globals and are not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/PolyVoiceAdapter.h"
#include "BiquadFilter.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kSingleOscMaxUnison = 8;

      struct SingleOscillatorParams
      {
         float vol = 0.25f;
         int osc = 1; // sine, square, triangle, saw, -saw, noise
         float pw = 0.5f;
         int mult = 3; // 1/8 .. 8
         int unison = 1;
         float detune = 0.0f; // octaves
         float width = 0.5f;
         float shuffle = 0.0f;
         float soften = 0.0f;
         float phase = 0.0f; // cycles
         int syncMode = 0; // off, ratio, frequency
         float syncFreq = 200.0f;
         float syncRatio = 1.0f;
         float attack = 10.0f;
         float decay = 1.0f;
         float sustain = 1.0f;
         float release = 10.0f;
         float fmax = 10000.0f; // at 10 kHz the filter is off
         float fmin = 10.0f;
         float q = 0.707f;
         float filterAttack = 1.0f;
         float filterDecay = 1.0f;
         float filterSustain = 1.0f;
         float filterRelease = 1000.0f;
         float velToVol = 1.0f;
         float velToEnv = 0.0f;
         int voices = 8;
         dsp::ExpressionRouting expression;
      };

      struct SingleOscillatorVoice
      {
         double cycles[kSingleOscMaxUnison]{}; // note cycles, wrapping at 2 for shuffle
         double sync[kSingleOscMaxUnison]{}; // slave phase in cycles while hard synced
         uint32_t noise = 0x2545f491u;
         dsp::Envelope filterEnvelope;
         BiquadFilter filter[2];
      };

      class SingleOscillatorModuleAdapter
      : public PolyVoiceAdapter<SingleOscillatorModuleAdapter, SingleOscillatorParams, SingleOscillatorVoice>
      {
      public:
         static constexpr bool kStereoVoices = true;

         const char* typeId() const override { return "singleoscillator"; }
         const char* displayName() const override { return "Single Oscillator"; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         static int voiceLimit(const SingleOscillatorParams& params) { return params.voices; }
         static dsp::EnvelopeSettings ampEnvelope(const SingleOscillatorParams& params);
         static float ampPeak(const SingleOscillatorParams& params, float velocity);
         void startVoice(SingleOscillatorVoice& voice, const PolyVoiceSlot& slot, const SingleOscillatorParams& params,
                         float sampleRate) const;
         void releaseVoice(SingleOscillatorVoice& voice, const PolyVoiceSlot& slot,
                           const SingleOscillatorParams& params) const;
         bool renderVoice(SingleOscillatorVoice& voice,
                          const PolyVoiceSlot& slot,
                          const SingleOscillatorParams& params,
                          float* const* out,
                          int count,
                          float sampleRate) const;

         /** One sample at `phase` in cycles [0, 1), advancing `dt` cycles a sample. */
         static float shape(const SingleOscillatorParams& params, float phase, float dt, uint32_t& noise);
      };
   } // namespace wasm
} // namespace bespoke
