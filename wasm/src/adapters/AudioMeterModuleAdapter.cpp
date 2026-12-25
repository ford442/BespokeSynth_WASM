/**
 * BespokeSynth WASM - Audio Meter adapter implementation
 */

#include "BespokeWasm/adapters/AudioMeterModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "maxlevel", .minValue = 0.1f, .maxValue = 4.0f, .defaultValue = 1.0f, .offset = offsetof(AudioMeterParams, maxLevel), .flags = kParamClamp, .label = "Full scale", .display = ParamDisplay::Decimal, },
         };
         static_assert(paramTableIdsAreIndices(kParams));
         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      ParamTable AudioMeterModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> AudioMeterModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> AudioMeterModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void AudioMeterModuleAdapter::processAudio(void* runtimeState,
                                                 const void* paramsPtr,
                                                 float* const* channels,
                                                 const WasmAudioProcessContext& context) const
      {
         (void)runtimeState;
         (void)paramsPtr;
         (void)channels;
         (void)context;
      }

      BESPOKE_REGISTER_MODULE(AudioMeterModuleAdapter);
   } // namespace wasm
} // namespace bespoke
