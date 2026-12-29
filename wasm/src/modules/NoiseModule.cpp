/**
 * BespokeSynth WASM - Noise canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      NoiseModule::NoiseModule(int id)
      : SliderPanelModule(id, "noise", "Noise", ModuleCategory::Synth,
                          slidersForType("noise",
                                         {
                                         { "color", "Color", SliderFormat::Choice, { "White", "Pink" } },
                                         { "volume", "Level", SliderFormat::Percent },
                                         }),
                          130.0f)
      {
      }

   } // namespace wasm
} // namespace bespoke
