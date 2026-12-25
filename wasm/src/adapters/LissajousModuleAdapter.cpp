/**
 * BespokeSynth WASM - Lissajous adapter implementation
 */

#include "BespokeWasm/adapters/LissajousModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "scale", .minValue = 0.5f, .maxValue = 4.0f, .defaultValue = 1.0f, .offset = offsetof(LissajousParams, scale), .flags = kParamClamp, .label = "Scale", .display = ParamDisplay::Decimal, },
            { .id = 1, .name = "autocorrelation", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .kind = ParamKind::Bool, .offset = offsetof(LissajousParams, autocorrelation), .flags = kParamClamp, .label = "Mono shape", .display = ParamDisplay::Integer, },
         };
         static_assert(paramTableIdsAreIndices(kParams));
         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      ParamTable LissajousModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> LissajousModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> LissajousModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void LissajousModuleAdapter::processAudio(void* runtimeState,
                                                const void* paramsPtr,
                                                float* const* channels,
                                                const WasmAudioProcessContext& context) const
      {
         (void)runtimeState;
         (void)paramsPtr;
         (void)channels;
         (void)context;
      }

      BESPOKE_REGISTER_MODULE(LissajousModuleAdapter);
   } // namespace wasm
} // namespace bespoke
