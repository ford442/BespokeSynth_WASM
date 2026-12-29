/**
 * BespokeSynth WASM - Gain canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      GainModule::GainModule(int id)
      : SliderPanelModule(id, "gain", "Gain", ModuleCategory::AudioEffect,
                          slidersForType("gain", { { "gain", "Gain", SliderFormat::GainDb } }), 130.0f)
      {
      }

   } // namespace wasm
} // namespace bespoke
