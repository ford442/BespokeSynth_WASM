/**
 * BespokeSynth WASM - Waveshaper / saturation adapter implementation
 */

#include "BespokeWasm/adapters/WaveshaperModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "drive", .minValue = 1.0f, .maxValue = 20.0f, .defaultValue = 2.0f, .offset = offsetof(WaveshaperParams, drive), .flags = kParamClamp, .widget = ParamWidget::Knob },
            { .id = 1, .name = "mode", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = static_cast<float>(kWaveshaperTanh), .kind = ParamKind::IntRound, .offset = offsetof(WaveshaperParams, mode), .flags = kParamClamp },
            { .id = 2, .name = "mix", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(WaveshaperParams, mix), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .widget = ParamWidget::Knob },
            { .id = 3, .name = "level", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.7f, .offset = offsetof(WaveshaperParams, level), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .widget = ParamWidget::Knob },
            { .id = 4, .name = "oversample", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(WaveshaperParams, oversample), .flags = kParamClamp | kParamRepublish },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" }, { PortType::Modulation, "Drive" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };

      }

      float WaveshaperModuleAdapter::shape(float x, int mode)
      {
         switch (mode)
         {
            case kWaveshaperSoft:
               return x / (1.0f + std::fabs(x));
            case kWaveshaperFold:
            {
               // Reflect into [-1, 1]: period-4 triangle through the origin.
               const float t = std::fmod(std::fabs(x + 1.0f), 4.0f);
               return (t < 2.0f ? t : 4.0f - t) - 1.0f;
            }
            case kWaveshaperHard:
               return std::max(-1.0f, std::min(1.0f, x));
            case kWaveshaperTanh:
            default:
               return std::tanh(x);
         }
      }

      ParamTable WaveshaperModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> WaveshaperModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> WaveshaperModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      int WaveshaperModuleAdapter::latencySamples(const void* params) const
      {
         return params ? dsp::Oversampler::latency(dsp::Oversampler::factorOf(paramsOf(params).oversample)) : 0;
      }

      void WaveshaperModuleAdapter::processAudio(void* runtimeState,
                                                 const void* paramsPtr,
                                                 float* const* channels,
                                                 const WasmAudioProcessContext& context) const
      {
         if (!paramsPtr || !channels)
            return;

         // Without a runtime state (a direct call) there is nothing to oversample with.
         WaveshaperRuntimeState* state = runtimeState ? &stateOf(runtimeState) : nullptr;
         const auto& params = paramsOf(paramsPtr);
         const int factor = state ? dsp::Oversampler::factorOf(params.oversample) : 1;
         if (state && factor != state->factor)
         {
            for (auto& oversampler : state->oversampler)
               oversampler.reset();
            state->factor = factor;
         }
         const float dry = 1.0f - params.mix;
         for (int ch = 0; ch < context.numChannels && ch < 2; ++ch)
         {
            float* buffer = channels[ch];
            for (int i = 0; i < context.numSamples; ++i)
            {
               // Drive CV scales drive by (1 + cv): an LFO at depth 1 sweeps 0..2x.
               float drive = params.drive;
               if (context.modulationBuffer)
                  drive = std::max(0.0f, drive * (1.0f + context.modulationBuffer[i]));
               // Dry and shaped both pass the oversampling filters, so the mix stays aligned.
               auto shaped = [&](float x)
               {
                  return (x * dry + shape(x * drive, params.mode) * params.mix) * params.level;
               };
               buffer[i] = state ? state->oversampler[ch].process(buffer[i], factor, shaped) : shaped(buffer[i]);
            }
         }
      }

      BESPOKE_REGISTER_MODULE(WaveshaperModuleAdapter);

   } // namespace wasm
} // namespace bespoke
