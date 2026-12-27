/**
 * BespokeSynth WASM - Macro adapter implementation
 */

#include "BespokeWasm/adapters/MacroModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "macro1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[0]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 1", .widget = ParamWidget::Knob },
            { .id = 1, .name = "macro2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[1]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 2", .widget = ParamWidget::Knob },
            { .id = 2, .name = "macro3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[2]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 3", .widget = ParamWidget::Knob },
            { .id = 3, .name = "macro4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[3]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 4", .widget = ParamWidget::Knob },
            { .id = 4, .name = "macro5", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[4]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 5", .widget = ParamWidget::Knob },
            { .id = 5, .name = "macro6", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[5]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 6", .widget = ParamWidget::Knob },
            { .id = 6, .name = "macro7", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[6]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 7", .widget = ParamWidget::Knob },
            { .id = 7, .name = "macro8", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(MacroParams, knob[7]), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp | kParamAudioRate, .label = "Macro 8", .widget = ParamWidget::Knob },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = {
            { PortType::Modulation, "Macro 1", PortChannels::Any, true },
            { PortType::Modulation, "Macro 2", PortChannels::Any, true },
            { PortType::Modulation, "Macro 3", PortChannels::Any, true },
            { PortType::Modulation, "Macro 4", PortChannels::Any, true },
            { PortType::Modulation, "Macro 5", PortChannels::Any, true },
            { PortType::Modulation, "Macro 6", PortChannels::Any, true },
            { PortType::Modulation, "Macro 7", PortChannels::Any, true },
            { PortType::Modulation, "Macro 8", PortChannels::Any, true },
         };
      }

      ParamTable MacroModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> MacroModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void MacroModuleAdapter::processAudio(void* runtimeState,
                                            const void* paramsPtr,
                                            float* const* channels,
                                            const WasmAudioProcessContext& context) const
      {
         (void)runtimeState;
         if (!paramsPtr || !channels)
            return;
         const MacroParams& params = paramsOf(paramsPtr);
         for (int k = 0; k < kMacroKnobs; ++k)
         {
            float* out = k == 0 ? channels[0] : (k <= context.auxModulationCount ? context.auxModulation[k - 1] : nullptr);
            if (!out)
               continue;
            // Turning, or driven by a cable or a morph, the knob moves sample by sample.
            if (const float* signal = paramSignal(context, static_cast<ParamId>(k)))
               std::copy_n(signal, context.numSamples, out);
            else
               std::fill_n(out, context.numSamples, params.knob[k]);
         }
      }

      BESPOKE_REGISTER_MODULE(MacroModuleAdapter);

   } // namespace wasm
} // namespace bespoke
