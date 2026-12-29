/**
 * BespokeSynth WASM - Reverb canvas UI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"

namespace bespoke
{
   namespace wasm
   {

      ReverbModule::ReverbModule(int id)
      : SliderPanelModule(id, "reverb", "Reverb", ModuleCategory::AudioEffect,
                          slidersForType("reverb",
                                         {
                                         { "room", "Room", SliderFormat::Percent },
                                         { "damping", "Damp", SliderFormat::Percent },
                                         { "mix", "Mix", SliderFormat::Percent },
                                         }),
                          140.0f)
      {
      }

   } // namespace wasm
} // namespace bespoke
