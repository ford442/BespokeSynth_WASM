/**
 * BespokeSynth WASM - Velocity scaler adapter implementation
 */

#include "BespokeWasm/adapters/VelocityScalerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "scale", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 1.0f, .offset = offsetof(VelocityScalerParams, scale), .flags = kParamClamp, .label = "Scale", .display = ParamDisplay::Decimal },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

      }

      ParamTable VelocityScalerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> VelocityScalerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> VelocityScalerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      bool VelocityScalerModuleAdapter::transformNoteOn(NoAdapterStorage& extra,
                                                        const VelocityScalerParams& params,
                                                        const WasmNoteProcessBlock& block,
                                                        const WasmNoteEvent& in,
                                                        int& pitch,
                                                        float& velocity) const
      {
         (void)extra;
         (void)block;
         (void)in;
         (void)pitch;
         velocity = std::max(1.0f / 127.0f, std::min(1.0f, velocity * params.scale));
         return true;
      }

      BESPOKE_REGISTER_MODULE(VelocityScalerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
