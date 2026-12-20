/**
 * BespokeSynth WASM - Input (microphone) source adapter implementation
 */

#include "BespokeWasm/adapters/InputModuleAdapter.h"
#include "BespokeWasm/DspSimd.h"
#include "BespokeWasm/InputAudioBus.h"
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
            { .id = 0, .name = "gain", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 1.0f, .offset = offsetof(InputParams, gain), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp },
            { .id = 1, .name = "mute", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Choice1, .offset = offsetof(InputParams, mute), .flags = kParamClamp },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };

      }

      ParamTable InputModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> InputModuleAdapter::inputPorts() const
      {
         return {};
      }

      std::span<const PortDescriptor> InputModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void InputModuleAdapter::processAudio(void* runtimeState,
                                            const void* paramsPtr,
                                            float* const* channels,
                                            const WasmAudioProcessContext& context) const
      {
         (void)runtimeState;
         if (!paramsPtr || !channels || !channels[0] || !context.inputAudio)
            return;
         const auto& params = *static_cast<const InputParams*>(paramsPtr);
         if (params.mute || params.gain <= 0.0f)
            return; // the engine hands sources a zeroed block
         for (int ch = 0; ch < context.numChannels; ++ch)
         {
            if (channels[ch])
               dsp::accumulateScaled(channels[ch], context.inputAudio, context.numSamples, params.gain);
         }
      }

      BESPOKE_REGISTER_MODULE(InputModuleAdapter);

   } // namespace wasm
} // namespace bespoke
