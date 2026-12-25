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

         /**
          * Saw and square are PolyBLEP (dsp/BlepOscillator.h); sine and triangle match the desktop.
          * A voice starting from silence plays its first sample unsmoothed: the step it starts on
          * comes from silence, not from the end of a previous cycle.
          */
         float renderSample(dsp::Waveform waveform, float& phase, bool& fresh, float frequency, float sampleRate)
         {
            const float hz = clampFloat(frequency, 0.0f, sampleRate * 0.45f);
            const float sample = dsp::blepSample(waveform, phase, fresh ? 0.0f : hz / sampleRate);
            fresh = false;
            phase += kTwoPi * hz / sampleRate;
            if (phase >= kTwoPi)
               phase = std::fmod(phase, kTwoPi);
            return sample;
         }

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "frequency", .minValue = 20.0f, .maxValue = 20000.0f, .defaultValue = 440.0f, .offset = offsetof(OscillatorParams, frequency) },
            { .id = 1, .name = "volume", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.7f, .offset = offsetof(OscillatorParams, volume), .smoothingMs = kParamSmoothingMs },
            { .id = 2, .name = "waveform", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::Int, .offset = offsetof(OscillatorParams, waveform) },
            { .id = 3, .name = "pressureTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(OscillatorParams, expression.pressureTarget), .flags = kParamClamp, .label = "Pressure to", .choices = dsp::kExpressionTargets },
            { .id = 4, .name = "pressureAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(OscillatorParams, expression.pressureAmount), .flags = kParamClamp, .label = "Pressure amt" },
            { .id = 5, .name = "slideTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(OscillatorParams, expression.slideTarget), .flags = kParamClamp, .label = "Slide to", .choices = dsp::kExpressionTargets },
            { .id = 6, .name = "slideAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(OscillatorParams, expression.slideAmount), .flags = kParamClamp, .label = "Slide amt" },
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

      void OscillatorModuleAdapter::processAudio(void* runtimeState,
                                                 const void* paramsPtr,
                                                 float* const* channels,
                                                 const WasmAudioProcessContext& context) const
      {
         float* buffer = channels ? channels[0] : nullptr;
         if (!runtimeState || !paramsPtr || !buffer)
            return;

         auto& state = *static_cast<OscillatorAdapterRuntimeState*>(runtimeState);
         const auto& params = *static_cast<const OscillatorParams*>(paramsPtr);
         const dsp::Waveform waveform = dsp::waveformOf(params.waveform);

         if (context.notes && context.noteCount > 0)
         {
            for (int noteIndex = 0; noteIndex < context.noteCount; ++noteIndex)
            {
               const auto& note = context.notes[noteIndex];
               if (isExpressionEvent(note))
               {
                  for (OscillatorVoice& voice : state.voices)
                  {
                     if (voice.gated && voice.expression.noteId() == note.noteId)
                        voice.expression.moveTo(note.expression, context.sampleRate);
                  }
               }
               else if (isPitchBendEvent(note))
               {
                  for (OscillatorVoice& voice : state.voices)
                  {
                     if (voice.gated && voice.pitch == note.pitch)
                        voice.frequency = noteFrequency(context.noteFrequencies, note.pitch) * pitchBendRatio(note.pitchBend);
                  }
               }
               else if (note.isNoteOn)
               {
                  OscillatorVoice* voice =
                  allocateVoice(state.voices, kOscillatorVoiceCount, state.ageCounter, note.pitch, note.noteId);
                  voice->fresh = !voice->gated;
                  voice->gated = true;
                  voice->pitch = note.pitch;
                  voice->velocity = clampFloat(note.velocity, 0.0f, 1.0f);
                  voice->frequency = noteFrequency(context.noteFrequencies, note.pitch) * pitchBendRatio(note.pitchBend);
                  voice->expression.start(gestureOf(note));
                  voice->tone.reset();
                  state.hasReceivedNote = true;
               }
               else if (OscillatorVoice* voice =
                        findGatedVoice(state.voices, kOscillatorVoiceCount, note.pitch, note.noteId))
               {
                  voice->gated = false;
                  state.hasReceivedNote = true;
               }
            }
         }

         const float volume = clampFloat(params.volume, 0.0f, 1.0f);
         // "Mod" input: exponential pitch modulation, 2 octaves per unit (as the filter's cutoff mod).
         const float* mod = context.modulationBuffer;
         auto modRatio = [mod](int i)
         {
            return mod ? std::exp2(clampFloat(mod[i], -4.0f, 4.0f) * 2.0f) : 1.0f;
         };
         const bool useVoices = context.hasNoteCable || state.hasReceivedNote;
         if (!useVoices)
         {
            bool fresh = !state.freeRunStarted;
            state.freeRunStarted = true;
            for (int i = 0; i < context.numSamples; ++i)
               buffer[i] = renderSample(waveform, state.freeRunPhase, fresh, params.frequency * modRatio(i), context.sampleRate);
            dsp::scale(buffer, context.numSamples, volume);
            return;
         }

         bool anyGated = false;
         for (int v = 0; v < kOscillatorVoiceCount; ++v)
         {
            if (state.voices[v].gated)
            {
               anyGated = true;
               break;
            }
         }

         if (!anyGated)
         {
            for (int i = 0; i < context.numSamples; ++i)
               buffer[i] = 0.0f;
            return;
         }

         for (int i = 0; i < context.numSamples; ++i)
            buffer[i] = 0.0f;

         for (int v = 0; v < kOscillatorVoiceCount; ++v)
         {
            OscillatorVoice& voice = state.voices[v];
            if (!voice.gated)
               continue;
            const float level = voice.velocity * volume;
            float scratch[kVoiceChunk];
            for (int start = 0; start < context.numSamples; start += kVoiceChunk)
            {
               const int count = std::min(kVoiceChunk, context.numSamples - start);
               if (voice.expression.active())
               {
                  voice.expression.advance(count);
                  // Frequency ramps per sample to where the gesture's bend is at the chunk's end.
                  const float from = voice.frequency * pitchBendRatio(voice.expression.from().pitchBend);
                  const float to = voice.frequency * pitchBendRatio(voice.expression.value().pitchBend);
                  const float step = (to - from) / static_cast<float>(count);
                  for (int i = 0; i < count; ++i)
                     scratch[i] = renderSample(waveform, voice.phase, voice.fresh, (from + step * static_cast<float>(i + 1)) * modRatio(start + i), context.sampleRate);
                  float* channel[1] = { scratch };
                  dsp::applyExpression(params.expression, voice.expression, voice.tone, channel, 1, count, context.sampleRate);
               }
               else
               {
                  for (int i = 0; i < count; ++i)
                     scratch[i] = renderSample(waveform, voice.phase, voice.fresh, voice.frequency * modRatio(start + i), context.sampleRate);
               }
               dsp::accumulateScaled(buffer + start, scratch, count, level);
            }
         }
      }

      BESPOKE_REGISTER_MODULE(OscillatorModuleAdapter);

   } // namespace wasm
} // namespace bespoke
