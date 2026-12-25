/**
 * BespokeSynth WASM - Note humanizer adapter
 *
 * Delays each note by a random 0..`time` ms and scales its velocity by a random
 * 1 +/- `velocity`. A note's off (and its bends and expression) waits as long as its on,
 * and one key's events never overtake each other. Reference only:
 * Source/NoteHumanizer.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/NoteScheduling.h"

namespace bespoke
{
   namespace wasm
   {
      struct NoteHumanizerParams
      {
         float time = 33.0f; // ms
         float velocity = 0.1f;
      };

      struct NoteHumanizerState
      {
         NoteHoldQueue<128> held;
         NoteRandom random;
         double delay[128]{}; // beats, rolled by the key's last note-on
         double lastBeat[128]{}; // the latest beat queued for the key
         int noteId[128]{};
      };

      class NoteHumanizerModuleAdapter : public AdapterStorage<NoteHumanizerParams, NoteHumanizerState>
      {
      public:
         const char* typeId() const override { return "notehumanizer"; }
         const char* displayName() const override { return "Note Humanizer"; }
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
