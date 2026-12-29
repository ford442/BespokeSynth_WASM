/**
 * BespokeSynth WASM - Pulse To Note canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      PulseToNoteModule::PulseToNoteModule(int id)
      : SliderPanelModule(id, "pulsetonote", "Pulse To Note", ModuleCategory::NoteEffect,
                          slidersForType("pulsetonote",
                                         {
                                         { "pitch", "Pitch", SliderFormat::Integer },
                                         { "gate", "Gate", SliderFormat::Percent },
                                         }),
                          140.0f)
      {
      }

   } // namespace wasm
} // namespace bespoke
