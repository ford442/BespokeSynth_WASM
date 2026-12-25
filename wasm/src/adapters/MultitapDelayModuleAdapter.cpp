/**
 * BespokeSynth WASM - Multitap delay adapter implementation
 */

#include "BespokeWasm/adapters/MultitapDelayModuleAdapter.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "dry", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(MultitapDelayParams, dry), .flags = kParamClamp, .label = "Dry", },
            { .id = 1, .name = "delay1", .minValue = 1.0f, .maxValue = 5000.0f, .defaultValue = 125.0f, .offset = offsetof(MultitapDelayParams, tap[0].delayMs), .flags = kParamClamp, .label = "Delay 1", .display = ParamDisplay::Millis, .logarithmic = true, },
            { .id = 2, .name = "gain1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(MultitapDelayParams, tap[0].gain), .flags = kParamClamp, .label = "Gain 1", },
            { .id = 3, .name = "feedback1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[0].feedback), .flags = kParamClamp, .label = "Feedback 1", },
            { .id = 4, .name = "pan1", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[0].pan), .flags = kParamClamp, .label = "Feedback pan 1", .display = ParamDisplay::Decimal, },
            { .id = 5, .name = "delay2", .minValue = 1.0f, .maxValue = 5000.0f, .defaultValue = 250.0f, .offset = offsetof(MultitapDelayParams, tap[1].delayMs), .flags = kParamClamp, .label = "Delay 2", .display = ParamDisplay::Millis, .logarithmic = true, },
            { .id = 6, .name = "gain2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.35f, .offset = offsetof(MultitapDelayParams, tap[1].gain), .flags = kParamClamp, .label = "Gain 2", },
            { .id = 7, .name = "feedback2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[1].feedback), .flags = kParamClamp, .label = "Feedback 2", },
            { .id = 8, .name = "pan2", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[1].pan), .flags = kParamClamp, .label = "Feedback pan 2", .display = ParamDisplay::Decimal, },
            { .id = 9, .name = "delay3", .minValue = 1.0f, .maxValue = 5000.0f, .defaultValue = 375.0f, .offset = offsetof(MultitapDelayParams, tap[2].delayMs), .flags = kParamClamp, .label = "Delay 3", .display = ParamDisplay::Millis, .logarithmic = true, },
            { .id = 10, .name = "gain3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.25f, .offset = offsetof(MultitapDelayParams, tap[2].gain), .flags = kParamClamp, .label = "Gain 3", },
            { .id = 11, .name = "feedback3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[2].feedback), .flags = kParamClamp, .label = "Feedback 3", },
            { .id = 12, .name = "pan3", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[2].pan), .flags = kParamClamp, .label = "Feedback pan 3", .display = ParamDisplay::Decimal, },
            { .id = 13, .name = "delay4", .minValue = 1.0f, .maxValue = 5000.0f, .defaultValue = 500.0f, .offset = offsetof(MultitapDelayParams, tap[3].delayMs), .flags = kParamClamp, .label = "Delay 4", .display = ParamDisplay::Millis, .logarithmic = true, },
            { .id = 14, .name = "gain4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[3].gain), .flags = kParamClamp, .label = "Gain 4", },
            { .id = 15, .name = "feedback4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[3].feedback), .flags = kParamClamp, .label = "Feedback 4", },
            { .id = 16, .name = "pan4", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MultitapDelayParams, tap[3].pan), .flags = kParamClamp, .label = "Feedback pan 4", .display = ParamDisplay::Decimal, },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
         constexpr float kCeiling = 4.0f; // feedback adds up; keep a runaway bounded
      }

      ParamTable MultitapDelayModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> MultitapDelayModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> MultitapDelayModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void MultitapDelayModuleAdapter::processAudio(void* runtimeState,
                                                    const void* paramsPtr,
                                                    float* const* channels,
                                                    const WasmAudioProcessContext& context) const
      {
         if (!runtimeState || !paramsPtr || !channels || !channels[0] || context.numSamples <= 0)
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const float sampleRate = std::max(1.0f, context.sampleRate);
         const int capacity = MultitapDelayState::kMaxSamples;
         const int numChannels = std::min(context.numChannels, 2);

         float delay[kMultitapTaps];
         float step[kMultitapTaps];
         for (int t = 0; t < kMultitapTaps; ++t)
         {
            const float target =
            std::max(1.0f, std::min(params.tap[t].delayMs * 0.001f * sampleRate, static_cast<float>(capacity - 2)));
            delay[t] = state.delay[t] > 0.0f ? state.delay[t] : target;
            step[t] = (target - delay[t]) / static_cast<float>(context.numSamples);
            state.delay[t] = target;
         }

         for (int ch = 0; ch < numChannels; ++ch)
         {
            float* data = channels[ch];
            float* line = state.lines[ch];
            int write = state.writeIndex;
            for (int i = 0; i < context.numSamples; ++i)
            {
               const float input = data[i];
               float out = input * params.dry;
               float stored = input;
               for (int t = 0; t < kMultitapTaps; ++t)
               {
                  const MultitapTapParams& tap = params.tap[t];
                  if (tap.gain <= 0.0f)
                     continue;
                  float read = static_cast<float>(write) - (delay[t] + step[t] * static_cast<float>(i));
                  if (read < 0.0f)
                     read += static_cast<float>(capacity);
                  const int first = static_cast<int>(read) % capacity;
                  const float fraction = read - static_cast<float>(static_cast<int>(read));
                  const float delayed = line[first] + (line[(first + 1) % capacity] - line[first]) * fraction;
                  out += delayed * tap.gain;
                  stored += delayed * tap.gain * tap.feedback * (ch == 0 ? 1.0f - tap.pan : 1.0f + tap.pan);
               }
               line[write] = std::max(-kCeiling, std::min(kCeiling, stored));
               data[i] = out;
               write = write + 1 == capacity ? 0 : write + 1;
            }
         }
         state.writeIndex = (state.writeIndex + context.numSamples) % capacity;
      }

      BESPOKE_REGISTER_MODULE(MultitapDelayModuleAdapter);
   } // namespace wasm
} // namespace bespoke
