/**
 * BespokeSynth WASM - Pressure to CV adapter implementation
 */

#include "BespokeWasm/adapters/PressureToCvModuleAdapter.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "min", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(ExpressionCvParams, min), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "Min" },
            { .id = 1, .name = "max", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(ExpressionCvParams, max), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp, .label = "Max" },
         };
         static_assert(paramTableIdsAreIndices(kParams));
      }

      ParamTable PressureToCvModuleAdapter::paramTable() const
      {
         return kParams;
      }

      BESPOKE_REGISTER_MODULE(PressureToCvModuleAdapter);

   } // namespace wasm
} // namespace bespoke
