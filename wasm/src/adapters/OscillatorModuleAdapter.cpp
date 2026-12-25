/**
 * BespokeSynth WASM - Oscillator source adapter implementation
 */

#include "BespokeWasm/adapters/OscillatorModuleAdapter.h"
#include "BespokeWasm/DspSimd.h"
#include "BespokeWasm/TuningTable.h"
#include "BespokeWasm/VoiceAllocator.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kTwoPi = 6.28318530717958647692f;
         // Voices render into a stack scratch chunk, then mix with a SIMD accumulate.
         constexpr int kVoiceChunk = 64;

         float clampFloat(float value, float minValue, float maxValue)
         {
            return std::max(minValue, std::min(maxValue, value));
         }

         /** How the unison oscillators of a voice are tuned, panned and scaled. */
         struct Unison
         {
            int count = 1;
            bool stereo = false;
            float ratio[kOscillatorMaxUnison] = { 1.0f };
            float gain[2][kOscillatorMaxUnison] = { { 1.0f }, { 1.0f } };
         };

         int unisonCount(const OscillatorParams& params)
         {
            return std::max(1, std::min(kOscillatorMaxUnison, params.unison));
         }

         bool isStereo(const OscillatorParams& params)
         {
            return unisonCount(params) > 1 && params.spread > 0.0f;
         }

         Unison unisonOf(const OscillatorParams& params)
         {
            Unison unison;
            unison.count = unisonCount(params);
            unison.stereo = isStereo(params);
            if (unison.count == 1)
               return unison;
            // As loud as one oscillator: the detuned ones add up like noise.
            const float level = 1.0f / std::sqrt(static_cast<float>(unison.count));
            const float spread = clampFloat(params.spread, 0.0f, 1.0f);
            for (int u = 0; u < unison.count; ++u)
            {
               const float place = 2.0f * static_cast<float>(u) / static_cast<float>(unison.count - 1) - 1.0f; // -1..1
               unison.ratio[u] = std::exp2(place * clampFloat(params.detune, 0.0f, 100.0f) / 1200.0f);
               unison.gain[0][u] = level * std::sqrt(1.0f - place * spread);
               unison.gain[1][u] = level * std::sqrt(1.0f + place * spread);
            }
            return unison;
         }

         /**
          * Where the oscillators of a note start: the first at 0, the others spread around the cycle so
          * they do not all peak at once. The same every time, so renders repeat.
          */
         void resetPhases(float* phases)
         {
            constexpr float kGoldenPart = 0.61803398875f;
            for (int u = 0; u < kOscillatorMaxUnison; ++u)
            {
               const float turns = static_cast<float>(u) * kGoldenPart;
               phases[u] = kTwoPi * (turns - std::floor(turns));
            }
         }

         /**
          * `count` samples (at most kVoiceChunk) of the unison oscillators at `hz` into out[0], and
          * out[1] when they are panned. Saw and square are PolyBLEP (dsp/BlepOscillator.h); sine and
          * triangle match the desktop. `fresh`: the first sample comes from silence and not from the end
          * of a cycle, so the step it starts on is not smoothed.
          */
         void renderOscillators(const OscillatorParams& params,
                                const Unison& unison,
                                float* phases,
                                bool fresh,
                                const float* hz,
                                float sampleRate,
                                float* const* out,
                                int count)
         {
            const dsp::Waveform waveform = dsp::waveformOf(params.waveform);
            const float width = clampFloat(params.pulseWidth, dsp::kMinPulseWidth, dsp::kMaxPulseWidth);
            const int channels = unison.stereo ? 2 : 1;
            for (int ch = 0; ch < channels; ++ch)
               std::fill(out[ch], out[ch] + count, 0.0f);
            float wave[kVoiceChunk];
            for (int u = 0; u < unison.count; ++u)
            {
               float phase = phases[u];
               for (int i = 0; i < count; ++i)
               {
                  const float tuned = clampFloat(hz[i] * unison.ratio[u], 0.0f, sampleRate * 0.45f);
                  wave[i] = dsp::blepSample(waveform, phase, fresh && i == 0 ? 0.0f : tuned / sampleRate, width);
                  phase += kTwoPi * tuned / sampleRate;
                  if (phase >= kTwoPi)
                     phase = std::fmod(phase, kTwoPi);
               }
               phases[u] = phase;
               for (int ch = 0; ch < channels; ++ch)
                  dsp::accumulateScaled(out[ch], wave, count, unison.gain[ch][u]);
            }
         }

         /** One block's settings, for the voices and for the tails of the ones being replaced. */
         struct VoiceRender
         {
            const OscillatorParams& params;
            const Unison& unison;
            float volume;
            float sampleRate;

            /** `count` samples of `voice` at its level; `modRatio(i)` is the Mod input's pitch ratio. */
            template <typename ModRatio>
            void operator()(OscillatorVoice& voice, float* const* out, int count, ModRatio&& modRatio) const
            {
               float hz[kVoiceChunk];
               if (voice.expression.active())
               {
                  voice.expression.advance(count);
                  // Frequency ramps per sample to where the gesture's bend is at the chunk's end.
                  const float from = voice.frequency * pitchBendRatio(voice.expression.from().pitchBend);
                  const float to = voice.frequency * pitchBendRatio(voice.expression.value().pitchBend);
                  const float step = (to - from) / static_cast<float>(count);
                  for (int i = 0; i < count; ++i)
                     hz[i] = (from + step * static_cast<float>(i + 1)) * modRatio(i);
               }
               else
               {
                  for (int i = 0; i < count; ++i)
                     hz[i] = voice.frequency * modRatio(i);
               }
               renderOscillators(params, unison, voice.phases, false, hz, sampleRate, out, count);
               const int channels = unison.stereo ? 2 : 1;
               dsp::applyExpression(params.expression, voice.expression, voice.tone, out, channels, count, sampleRate);
               voice.amp.apply(out, channels, count);
               for (int ch = 0; ch < channels; ++ch)
                  dsp::scale(out[ch], count, voice.velocity * volume);
            }
         };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "frequency", .minValue = 20.0f, .maxValue = 20000.0f, .defaultValue = 440.0f, .offset = offsetof(OscillatorParams, frequency) },
            { .id = 1, .name = "volume", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.7f, .offset = offsetof(OscillatorParams, volume), .smoothingMs = kParamSmoothingMs },
            { .id = 2, .name = "waveform", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::Int, .offset = offsetof(OscillatorParams, waveform) },
            { .id = 3, .name = "pressureTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(OscillatorParams, expression.pressureTarget), .flags = kParamClamp, .label = "Pressure to", .choices = dsp::kExpressionTargets },
            { .id = 4, .name = "pressureAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(OscillatorParams, expression.pressureAmount), .flags = kParamClamp, .label = "Pressure amt" },
            { .id = 5, .name = "slideTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(OscillatorParams, expression.slideTarget), .flags = kParamClamp, .label = "Slide to", .choices = dsp::kExpressionTargets },
            { .id = 6, .name = "slideAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(OscillatorParams, expression.slideAmount), .flags = kParamClamp, .label = "Slide amt" },
            { .id = 7, .name = "pulseWidth", .minValue = dsp::kMinPulseWidth, .maxValue = dsp::kMaxPulseWidth, .defaultValue = 0.5f, .offset = offsetof(OscillatorParams, pulseWidth), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "Pulse width" },
            { .id = 8, .name = "unison", .minValue = 1.0f, .maxValue = static_cast<float>(kOscillatorMaxUnison), .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(OscillatorParams, unison), .flags = kParamClamp, .label = "Unison" },
            { .id = 9, .name = "detune", .minValue = 0.0f, .maxValue = 100.0f, .defaultValue = 10.0f, .offset = offsetof(OscillatorParams, detune), .flags = kParamClamp, .label = "Detune" },
            { .id = 10, .name = "spread", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(OscillatorParams, spread), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "Spread" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Pitch" }, { PortType::Modulation, "Mod" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      ParamTable OscillatorModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> OscillatorModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> OscillatorModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      int OscillatorModuleAdapter::outputChannelCount(const void* params, const WasmAudioProcessContext& context) const
      {
         (void)context;
         return params && isStereo(paramsOf(params)) ? 2 : 1;
      }

      void OscillatorModuleAdapter::processAudio(void* runtimeState,
                                                 const void* paramsPtr,
                                                 float* const* channels,
                                                 const WasmAudioProcessContext& context) const
      {
         if (!runtimeState || !paramsPtr || !channels || !channels[0])
            return;

         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const float volume = clampFloat(params.volume, 0.0f, 1.0f);
         const Unison unison = unisonOf(params);
         const VoiceRender render{ params, unison, volume, context.sampleRate };
         // "Mod" input: exponential pitch modulation, 2 octaves per unit (as the filter's cutoff mod).
         const float* mod = context.modulationBuffer;
         auto modRatio = [mod](int i)
         {
            return mod ? std::exp2(clampFloat(mod[i], -4.0f, 4.0f) * 2.0f) : 1.0f;
         };
         // Tails are rendered ahead at a note-on (frame 0), with the modulation where it is now.
         const float modNow = context.numSamples > 0 ? modRatio(0) : 1.0f;
         auto heldRatio = [modNow](int)
         {
            return modNow;
         };
         const dsp::EnvelopeSettings envelope = gateEnvelope(kDeclickAttackMs, kDeclickReleaseMs);

         if (context.noteSourceKey != state.noteSourceKey)
         {
            state.noteSourceKey = context.noteSourceKey;
            releaseHeldVoices(state.voices, kOscillatorVoiceCount);
         }
         for (int noteIndex = 0; context.notes && noteIndex < context.noteCount; ++noteIndex)
         {
            const auto& note = context.notes[noteIndex];
            if (isExpressionEvent(note))
            {
               // Released voices follow too: a finger still moves while the note rings out.
               for (OscillatorVoice& voice : state.voices)
               {
                  if (!voice.amp.idle() && voice.expression.noteId() == note.noteId)
                     voice.expression.moveTo(note.expression, context.sampleRate);
               }
            }
            else if (isPitchBendEvent(note))
            {
               for (OscillatorVoice& voice : state.voices)
               {
                  if (!voice.amp.idle() && voice.pitch == note.pitch)
                     voice.frequency = noteFrequency(context.noteFrequencies, note.pitch) * pitchBendRatio(note.pitchBend);
               }
            }
            else if (note.isNoteOn)
            {
               endRingingVoices(state.voices, kOscillatorVoiceCount);
               OscillatorVoice& voice = pickVoice(state.voices, kOscillatorVoiceCount, note.pitch, note.noteId);
               if (!voice.amp.idle())
               {
                  // Its last note (a stolen voice, or this key again) fades out under the new one.
                  voice.amp.prepare(envelope, context.sampleRate);
                  state.tail.add(unison.stereo, [&](float* const* out, int count)
                                 {
                                    render(voice, out, count, heldRatio);
                                    return count;
                                 });
               }
               voice.gated = true;
               voice.pitch = note.pitch;
               voice.age = ++state.ageCounter;
               voice.velocity = clampFloat(note.velocity, 0.0f, 1.0f);
               voice.frequency = noteFrequency(context.noteFrequencies, note.pitch) * pitchBendRatio(note.pitchBend);
               voice.expression.start(gestureOf(note));
               voice.tone.reset();
               voice.amp.reset();
               voice.amp.start();
               resetPhases(voice.phases);
               state.hasReceivedNote = true;
            }
            else if (liftVoices(state.voices, kOscillatorVoiceCount, note.pitch, note.noteId, context.downstreamReleaseMs,
                                context.sampleRate))
            {
               state.hasReceivedNote = true;
            }
         }

         float scratch[2][kVoiceChunk];
         float* voiceOut[2] = { scratch[0], scratch[1] };
         auto mix = [&](int start, int count)
         {
            if (unison.stereo && context.numChannels == 1)
            {
               dsp::accumulateScaled(channels[0] + start, scratch[0], count, 0.5f);
               dsp::accumulateScaled(channels[0] + start, scratch[1], count, 0.5f);
               return;
            }
            for (int ch = 0; ch < context.numChannels; ++ch)
               dsp::accumulateScaled(channels[ch] + start, scratch[unison.stereo ? ch : 0], count, 1.0f);
         };
         for (int ch = 0; ch < context.numChannels; ++ch)
            std::fill(channels[ch], channels[ch] + context.numSamples, 0.0f);

         float hz[kVoiceChunk];
         if (!context.hasNoteCable && !state.hasReceivedNote)
         {
            if (!state.freeRunStarted)
               resetPhases(state.freeRunPhases);
            for (int start = 0; start < context.numSamples; start += kVoiceChunk)
            {
               const int count = std::min(kVoiceChunk, context.numSamples - start);
               for (int i = 0; i < count; ++i)
                  hz[i] = params.frequency * modRatio(start + i);
               renderOscillators(params, unison, state.freeRunPhases, !state.freeRunStarted, hz, context.sampleRate, voiceOut, count);
               state.freeRunStarted = true;
               mix(start, count);
            }
            for (int ch = 0; ch < context.numChannels; ++ch)
               dsp::scale(channels[ch], context.numSamples, volume);
            return;
         }
         if (state.freeRunStarted)
         {
            // The first note (or note cable) takes over from the free-running tone.
            std::fill(hz, hz + kVoiceChunk, params.frequency * modNow);
            state.tail.add(unison.stereo, [&](float* const* out, int count)
                           {
                              renderOscillators(params, unison, state.freeRunPhases, false, hz, context.sampleRate, out, count);
                              for (int ch = 0; ch < (unison.stereo ? 2 : 1); ++ch)
                                 dsp::scale(out[ch], count, volume);
                              return count;
                           });
            state.freeRunStarted = false;
         }

         for (OscillatorVoice& voice : state.voices)
         {
            if (voice.amp.idle())
               continue;
            voice.amp.prepare(envelope, context.sampleRate);
            for (int start = 0; start < context.numSamples && !voice.amp.idle(); start += kVoiceChunk)
            {
               const int count = std::min(kVoiceChunk, context.numSamples - start);
               render(voice, voiceOut, count, [&](int i)
                      {
                         return modRatio(start + i);
                      });
               mix(start, count);
            }
         }
         state.tail.mixInto(channels, context.numChannels, context.numSamples);
      }

      BESPOKE_REGISTER_MODULE(OscillatorModuleAdapter);

   } // namespace wasm
} // namespace bespoke
