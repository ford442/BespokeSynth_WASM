/**
 * BespokeSynth WASM - Multiband compressor adapter implementation
 */

#include "BespokeWasm/adapters/MultibandCompressorModuleAdapter.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "mix", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(MultibandCompressorParams, mix), .flags = kParamClamp, .label = "Dry / wet", },
            { .id = 1, .name = "bands", .minValue = 1.0f, .maxValue = 10.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(MultibandCompressorParams, bands), .flags = kParamClamp, .label = "Bands", },
            { .id = 2, .name = "fmin", .minValue = 70.0f, .maxValue = 400.0f, .defaultValue = 150.0f, .offset = offsetof(MultibandCompressorParams, fmin), .flags = kParamClamp, .label = "Low split", .display = ParamDisplay::Hertz, .logarithmic = true, },
            { .id = 3, .name = "fmax", .minValue = 300.0f, .maxValue = 20000.0f, .defaultValue = 7500.0f, .offset = offsetof(MultibandCompressorParams, fmax), .flags = kParamClamp, .label = "High split", .display = ParamDisplay::Hertz, .logarithmic = true, },
            { .id = 4, .name = "ring", .minValue = 0.0001f, .maxValue = 0.1f, .defaultValue = 0.01f, .offset = offsetof(MultibandCompressorParams, ringSeconds), .flags = kParamClamp, .label = "Ring time", .display = ParamDisplay::Decimal, .logarithmic = true, },
            { .id = 5, .name = "maxband", .minValue = 0.001f, .maxValue = 1.0f, .defaultValue = 0.3f, .offset = offsetof(MultibandCompressorParams, maxBand), .flags = kParamClamp, .label = "Peak limit", .display = ParamDisplay::Decimal, },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
         constexpr double kButterworthQ = 0.70710678;
         constexpr float kMaxMakeup = 10.0f;

         void design(BiquadFilter& filter, FilterType type, float frequency, float sampleRate)
         {
            filter.SetSampleRate(sampleRate);
            filter.SetFilterType(type);
            filter.mF = frequency;
            filter.mQ = static_cast<float>(kButterworthQ);
            filter.UpdateFilterCoeff();
         }
      }

      float MultibandCompressorModuleAdapter::splitFrequency(float fmin, float fmax, int bands, int band)
      {
         const float low = std::max(10.0f, fmin);
         const float high = std::max(low, fmax);
         return low * std::pow(high / low, static_cast<float>(band + 1) / static_cast<float>(std::max(1, bands)));
      }

      ParamTable MultibandCompressorModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> MultibandCompressorModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> MultibandCompressorModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void MultibandCompressorModuleAdapter::processAudio(void* runtimeState,
                                                          const void* paramsPtr,
                                                          float* const* channels,
                                                          const WasmAudioProcessContext& context) const
      {
         if (!runtimeState || !paramsPtr || !channels || !channels[0])
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const float sampleRate = std::max(1.0f, context.sampleRate);
         const int bands = std::max(1, std::min(kMultibandMaxBands, params.bands));

         if (bands != state.bands || sampleRate != state.sampleRate || params.fmin != state.fmin || params.fmax != state.fmax)
         {
            for (int band = 0; band < bands; ++band)
            {
               const float frequency =
               std::min(splitFrequency(params.fmin, params.fmax, bands, band), sampleRate * 0.45f);
               for (auto& channel : state.split)
               {
                  for (int section = 0; section < 2; ++section)
                  {
                     design(channel[band].low[section], kFilterType_Lowpass, frequency, sampleRate);
                     design(channel[band].high[section], kFilterType_Highpass, frequency, sampleRate);
                  }
               }
            }
            state.bands = bands;
            state.sampleRate = sampleRate;
            state.fmin = params.fmin;
            state.fmax = params.fmax;
         }

         const float decay = std::pow(0.5f, 1.0f / (std::max(0.0001f, params.ringSeconds) * sampleRate));
         const float limit = std::max(0.001f, params.maxBand);
         for (int ch = 0; ch < std::min(context.numChannels, 2); ++ch)
         {
            float* data = channels[ch];
            for (int i = 0; i < context.numSamples; ++i)
            {
               float rest = data[i];
               float wet = 0.0f;
               for (int band = 0; band < bands; ++band)
               {
                  auto& split = state.split[ch][band];
                  const float low = split.low[1].Filter(split.low[0].Filter(rest));
                  rest = split.high[1].Filter(split.high[0].Filter(rest));
                  float& peak = state.peak[ch][band];
                  const float level = std::fabs(low);
                  peak = level >= peak ? std::min(level, limit) : peak * decay;
                  wet += low * (peak > 1.0f / kMaxMakeup ? 1.0f / peak : kMaxMakeup);
               }
               wet += rest;
               data[i] += (wet - data[i]) * params.mix;
            }
         }
      }

      BESPOKE_REGISTER_MODULE(MultibandCompressorModuleAdapter);
   } // namespace wasm
} // namespace bespoke
