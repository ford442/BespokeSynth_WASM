/**
 * BespokeSynth WASM - Keyboard display adapter
 *
 * A piano keyboard in the note path that lights the held notes. Reference only:
 * Source/KeyboardDisplay.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      struct KeyboardDisplayParams
      {
         int rootOctave = 3; // the lowest C shown: MIDI note rootOctave * 12
         int octaves = 3;
      };

      class KeyboardDisplayModuleAdapter : public AdapterStorage<KeyboardDisplayParams>
      {
      public:
         const char* typeId() const override { return "keyboarddisplay"; }
         const char* displayName() const override { return "Keyboard Display"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         WasmTapKind tapKind() const override { return WasmTapKind::Notes; }
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         // Notes pass through; the panel draws the held ones from the module's tap.
         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
      };
   } // namespace wasm
} // namespace bespoke
