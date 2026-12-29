/**
 * BespokeSynth WASM - Delay canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      DelayModule::DelayModule(int id)
      : SliderPanelModule(id, "delay", "Delay", ModuleCategory::AudioEffect,
                          slidersForType("delay",
                                         {
                                         { "time", "Time", SliderFormat::Seconds, {}, true },
                                         { "feedback", "Feedback", SliderFormat::Percent },
                                         { "mix", "Mix", SliderFormat::Percent },
                                         { "pingpong", "Ping-pong", SliderFormat::Percent },
                                         }),
                          140.0f)
      {
      }

   } // namespace wasm
} // namespace bespoke
