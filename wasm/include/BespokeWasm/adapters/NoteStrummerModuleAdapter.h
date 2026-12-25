/**
 * BespokeSynth WASM - Note strummer adapter
 *
 * Held notes make no sound until `strum` sweeps past them: they are spread evenly along
 * 0..1 in the order they were pressed, and each crossing plays one (again, if it is still
 * sounding). Sweep it by hand or with a modulator. A jump of the whole range counts as a
 * wrap, not a strum. Reference only: Source/NoteStrummer.cpp is a drawable module and is
 * not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/NoteProcessorUtil.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kStrummerMaxNotes = 32;

      struct NoteStrummerParams
      {
         float strum = 0.0f;
      };

      struct NoteStrummerState
      {
         struct Key
         {
            int pitch = 0;
            int channel = 0;
            NoteGesture gesture{};
            bool sounding = false;
            float bend = 0.0f; // semitones, as last received
         };

         Key keys[kStrummerMaxNotes];
         int count = 0;
         float position = 0.0f;
         bool primed = false;
      };

      class NoteStrummerModuleAdapter : public AdapterStorage<NoteStrummerParams, NoteStrummerState>
      {
      public:
         const char* typeId() const override { return "notestrummer"; }
         const char* displayName() const override { return "Note Strummer"; }
         ModuleCategory category() const override { return ModuleCategory::NoteEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         // Input notes were snapped to the Scale on the way in.
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
         void stopRuntimeState(void* runtimeState) const override;
      };
   } // namespace wasm
} // namespace bespoke
