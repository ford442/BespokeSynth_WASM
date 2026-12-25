/**
 * BespokeSynth WASM - Single oscillator synth adapter implementation
 */

#include "BespokeWasm/adapters/SingleOscillatorModuleAdapter.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kWaves[] = { "sine", "square", "triangle", "saw", "-saw", "noise" };
         constexpr const char* kMultNames[] = { "1/8", "1/4", "1/2", "1", "2", "4", "8" };
         constexpr float kMult[] = { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f };
         constexpr const char* kSyncNames[] = { "off", "ratio", "freq" };
         constexpr const char* kTargets[] = { "off", "volume", "cutoff" };
         enum Wave
         {
            kSine,
            kSquare,
            kTriangle,
            kSaw,
            kNegSaw,
            kNoise
         };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "vol", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.25f, .offset = offsetof(SingleOscillatorParams, vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 1, .name = "osc", .minValue = 0.0f, .maxValue = 5.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, osc), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 2, .name = "pw", .minValue = 0.01f, .maxValue = 0.99f, .defaultValue = 0.5f, .offset = offsetof(SingleOscillatorParams, pw), .flags = kParamClamp, .label = "Pulse width", .display = ParamDisplay::Decimal },
            { .id = 3, .name = "mult", .minValue = 0.0f, .maxValue = 6.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, mult), .flags = kParamClamp, .label = "Multiply", .choices = kMultNames },
            { .id = 4, .name = "unison", .minValue = 1.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, unison), .flags = kParamClamp, .label = "Unison" },
            { .id = 5, .name = "detune", .minValue = -0.05f, .maxValue = 0.05f, .defaultValue = 0.0f, .offset = offsetof(SingleOscillatorParams, detune), .flags = kParamClamp, .label = "Detune", .display = ParamDisplay::Decimal },
            { .id = 6, .name = "width", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(SingleOscillatorParams, width), .flags = kParamClamp, .label = "Width" },
            { .id = 7, .name = "shuffle", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SingleOscillatorParams, shuffle), .flags = kParamClamp, .label = "Shuffle" },
            { .id = 8, .name = "soften", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SingleOscillatorParams, soften), .flags = kParamClamp, .label = "Soften" },
            { .id = 9, .name = "phase", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SingleOscillatorParams, phase), .flags = kParamClamp, .label = "Phase" },
            { .id = 10, .name = "syncmode", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, syncMode), .flags = kParamClamp, .label = "Sync", .choices = kSyncNames },
            { .id = 11, .name = "syncf", .minValue = 10.0f, .maxValue = 999.9f, .defaultValue = 200.0f, .offset = offsetof(SingleOscillatorParams, syncFreq), .flags = kParamClamp, .label = "Sync freq", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 12, .name = "syncratio", .minValue = 0.1f, .maxValue = 10.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, syncRatio), .flags = kParamClamp, .label = "Sync ratio", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 13, .name = "attack", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 10.0f, .offset = offsetof(SingleOscillatorParams, attack), .flags = kParamClamp, .label = "Attack", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 14, .name = "decay", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, decay), .flags = kParamClamp, .label = "Decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 15, .name = "sustain", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, sustain), .flags = kParamClamp, .label = "Sustain" },
            { .id = 16, .name = "release", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 10.0f, .offset = offsetof(SingleOscillatorParams, release), .flags = kParamClamp, .label = "Release", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 17, .name = "fmax", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(SingleOscillatorParams, fmax), .flags = kParamClamp, .label = "Cutoff max", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 18, .name = "fmin", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(SingleOscillatorParams, fmin), .flags = kParamClamp, .label = "Cutoff min", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 19, .name = "q", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(SingleOscillatorParams, q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 20, .name = "fattack", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, filterAttack), .flags = kParamClamp, .label = "Filt attack", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 21, .name = "fdecay", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, filterDecay), .flags = kParamClamp, .label = "Filt decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 22, .name = "fsustain", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, filterSustain), .flags = kParamClamp, .label = "Filt sustain" },
            { .id = 23, .name = "frelease", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 1000.0f, .offset = offsetof(SingleOscillatorParams, filterRelease), .flags = kParamClamp, .label = "Filt release", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 24, .name = "vel2vol", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, velToVol), .flags = kParamClamp, .label = "Vel to volume", .display = ParamDisplay::Decimal },
            { .id = 25, .name = "vel2env", .minValue = -1.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .offset = offsetof(SingleOscillatorParams, velToEnv), .flags = kParamClamp, .label = "Vel to filter", .display = ParamDisplay::Decimal },
            { .id = 26, .name = "voices", .minValue = 1.0f, .maxValue = 8.0f, .defaultValue = 8.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, voices), .flags = kParamClamp, .label = "Voices" },
            { .id = 27, .name = "pressureTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, expression.pressureTarget), .flags = kParamClamp, .label = "Pressure to", .choices = kTargets },
            { .id = 28, .name = "pressureAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, expression.pressureAmount), .flags = kParamClamp, .label = "Pressure amt" },
            { .id = 29, .name = "slideTarget", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(SingleOscillatorParams, expression.slideTarget), .flags = kParamClamp, .label = "Slide to", .choices = kTargets },
            { .id = 30, .name = "slideAmount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(SingleOscillatorParams, expression.slideAmount), .flags = kParamClamp, .label = "Slide amt" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
         /** Detune of each unison oscillator, as a fraction of `detune` (and its pan). */
         constexpr float kDetuneFactor[kSingleOscMaxUnison] = { 1.0f, 0.0f, -0.65f, 0.42f, -0.23f, 0.81f, -0.9f, 0.57f };
         constexpr float kFilterOff = 9999.0f;

         float wrapCycle(float phase)
         {
            return phase - std::floor(phase);
         }
      }


      ParamTable SingleOscillatorModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> SingleOscillatorModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> SingleOscillatorModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      dsp::EnvelopeSettings SingleOscillatorModuleAdapter::ampEnvelope(const SingleOscillatorParams& params)
      {
         return { params.attack, params.decay, params.sustain, params.release };
      }

      float SingleOscillatorModuleAdapter::ampPeak(const SingleOscillatorParams& params, float velocity)
      {
         return std::max(0.0f, std::min(1.0f, 1.0f + params.velToVol * (velocity - 1.0f)));
      }

      float SingleOscillatorModuleAdapter::shape(const SingleOscillatorParams& params, float phase, float dt, uint32_t& noise)
      {
         const float pw = std::max(0.01f, std::min(0.99f, params.pw));
         const float soften = std::max(0.0f, std::min(1.0f, params.soften));
         float sample = 0.0f;
         switch (params.osc)
         {
            case kSquare:
               if (soften > 0.0f)
               {
                  // The desktop's softened pulse: a clipped triangle.
                  const float shifted = wrapCycle(phase + 0.75f - (pw - 0.5f) * 0.5f);
                  const float triangle = std::fabs(shifted - 0.5f) * 4.0f - 1.0f + (pw - 0.5f) * 2.0f;
                  return std::max(-1.0f, std::min(1.0f, triangle / soften));
               }
               return (phase < pw ? 1.0f : -1.0f) + dsp::polyBlep(phase, dt) - dsp::polyBlep(wrapCycle(phase - pw), dt);
            case kSaw:
            case kNegSaw:
               if (soften > 0.0f)
               {
                  const float rise = 1.0f - soften;
                  sample = phase < rise ? phase / rise * 2.0f - 1.0f : 1.0f - (phase - rise) / soften * 2.0f;
               }
               else
               {
                  sample = phase * 2.0f - 1.0f - dsp::polyBlep(phase, dt);
               }
               if (params.osc == kNegSaw)
                  sample = -sample;
               break;
            case kTriangle:
               sample = std::fabs(wrapCycle(phase + 0.25f) - 0.5f) * 4.0f - 1.0f;
               break;
            case kNoise:
               noise ^= noise << 13;
               noise ^= noise >> 17;
               noise ^= noise << 5;
               sample = static_cast<float>(noise >> 8) / 8388608.0f - 1.0f;
               break;
            case kSine:
            default:
               sample = std::sin(phase * dsp::kBlepTwoPi);
               break;
         }
         // Pulse width bends the other shapes, as on the desktop (a bias curve).
         if (pw != 0.5f)
         {
            const float bias = 0.2f * std::exp(std::log(25.0f) * pw);
            sample = (std::pow(std::max(0.0f, std::min(1.0f, sample * 0.5f + 0.5f)), bias) - 0.5f) * 2.0f;
         }
         return sample;
      }

      void SingleOscillatorModuleAdapter::startVoice(SingleOscillatorVoice& voice,
                                                     const PolyVoiceSlot& slot,
                                                     const SingleOscillatorParams& params,
                                                     float sampleRate) const
      {
         (void)sampleRate;
         for (int u = 0; u < kSingleOscMaxUnison; ++u)
         {
            voice.cycles[u] = 0.0;
            voice.sync[u] = 0.0;
         }
         for (BiquadFilter& filter : voice.filter)
            filter.Clear();
         if (slot.stolen)
            voice.filterEnvelope.reset();
         voice.filterEnvelope.start(std::max(0.0f, std::min(1.0f, 1.0f + params.velToEnv * (slot.velocity - 1.0f))));
      }

      void SingleOscillatorModuleAdapter::releaseVoice(SingleOscillatorVoice& voice,
                                                       const PolyVoiceSlot& slot,
                                                       const SingleOscillatorParams& params) const
      {
         (void)slot;
         (void)params;
         voice.filterEnvelope.stop();
      }

      bool SingleOscillatorModuleAdapter::renderVoice(SingleOscillatorVoice& voice,
                                                      const PolyVoiceSlot& slot,
                                                      const SingleOscillatorParams& params,
                                                      float* const* out,
                                                      int count,
                                                      float sampleRate) const
      {
         float* left = out[0];
         float* right = out[1];
         std::fill(left, left + count, 0.0f);
         std::fill(right, right + count, 0.0f);

         const int unison = std::max(1, std::min(kSingleOscMaxUnison, params.unison));
         const float frequency = slot.frequency * kMult[std::max(0, std::min(6, params.mult))];
         const float gain = params.vol * 0.4f / static_cast<float>(unison);
         const float shuffle = std::max(0.0f, std::min(0.99f, params.shuffle));
         for (int u = 0; u < unison; ++u)
         {
            const float factor = kDetuneFactor[u];
            const float pitch = frequency * std::exp2(params.detune * factor);
            const float increment = std::max(0.0f, std::min(0.5f, pitch / sampleRate));
            const float slave = params.syncMode == 1 ? pitch * params.syncRatio : params.syncFreq;
            const float syncIncrement = std::max(0.0f, std::min(0.5f, slave / sampleRate));
            const float level = gain * (u >= 2 ? 1.0f - factor * 0.5f : 1.0f);
            const float pan = unison == 1 ? 0.0f : (u == 0 ? -1.0f : (u == 1 ? 1.0f : factor)) * params.width;
            const float gainLeft = level * std::min(1.0f, 1.0f - pan);
            const float gainRight = level * std::min(1.0f, 1.0f + pan);
            const float offset = params.phase * (1.0f + static_cast<float>(u) / static_cast<float>(unison));

            double cycles = voice.cycles[u];
            double sync = voice.sync[u];
            for (int i = 0; i < count; ++i)
            {
               float phase;
               float dt;
               if (params.syncMode != 0)
               {
                  phase = wrapCycle(static_cast<float>(sync));
                  dt = syncIncrement;
               }
               else
               {
                  phase = static_cast<float>(cycles) + offset;
                  dt = increment;
                  if (shuffle > 0.0f)
                  {
                     // Two cycles share their time unevenly: the first gets 1 + shuffle of it.
                     phase -= 2.0f * std::floor(phase * 0.5f);
                     const float point = 1.0f + shuffle;
                     phase = phase < point ? phase / point : (phase - point) / (1.0f - shuffle);
                     dt = std::min(0.5f, dt / (1.0f - shuffle));
                  }
                  phase = wrapCycle(phase);
               }
               const float sample = shape(params, phase, dt, voice.noise);
               left[i] += sample * gainLeft;
               right[i] += sample * gainRight;

               const double next = cycles + increment;
               sync += syncIncrement;
               if (std::floor(next) != std::floor(cycles))
                  sync = (next - std::floor(next)) * (increment > 0.0f ? syncIncrement / increment : 0.0f);
               cycles = next >= 2.0 ? next - 2.0 : next;
            }
            voice.cycles[u] = cycles;
            voice.sync[u] = sync;
         }

         voice.filterEnvelope.prepare(
         { params.filterAttack, params.filterDecay, params.filterSustain, params.filterRelease }, sampleRate);
         float level = 0.0f;
         for (int i = 0; i < count; ++i)
            level = voice.filterEnvelope.next();
         if (params.fmax < kFilterOff)
         {
            const float cutoff = params.fmin + (params.fmax - params.fmin) * level;
            BiquadFilter& lead = voice.filter[0];
            lead.SetSampleRate(sampleRate);
            lead.mF = std::max(10.0f, std::min(cutoff, sampleRate * 0.45f));
            lead.mQ = params.q;
            lead.UpdateFilterCoeff();
            voice.filter[1].CopyCoeffFrom(lead);
            for (int i = 0; i < count; ++i)
            {
               left[i] = lead.Filter(left[i]);
               right[i] = voice.filter[1].Filter(right[i]);
            }
         }
         return true;
      }

      BESPOKE_REGISTER_MODULE(SingleOscillatorModuleAdapter);
   } // namespace wasm
} // namespace bespoke
