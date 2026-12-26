/**
 * BespokeSynth WASM - Macro adapter
 *
 * Eight knobs, each a Modulation output running 0..1. One knob drives as many controls as it has
 * cables; each cable has its own depth, polarity and curve (ModCurve). Reference only:
 * Source/MacroSlider.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kMacroKnobs = 8;
      static_assert(kMacroKnobs == 1 + kMaxAuxModulationOutputs);

      struct MacroParams
      {
         float knob[kMacroKnobs]{};
      };

      class MacroModuleAdapter : public AdapterStorage<MacroParams>
      {
      public:
         const char* typeId() const override { return "macro"; }
         const char* displayName() const override { return "Macro"; }
         ModuleCategory category() const override { return ModuleCategory::Modulator; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::ModulationSource; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;
      };

   } // namespace wasm
} // namespace bespoke
