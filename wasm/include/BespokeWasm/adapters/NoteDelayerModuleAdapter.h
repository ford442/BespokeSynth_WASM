/**
 * BespokeSynth WASM - Note delayer adapter
 *
 * Plays every note later by `delay` (in measures) or `delayms`, as `units` says. A change
 * of delay applies to notes that arrive after it. Reference only: Source/NoteDelayer.cpp is
 * a drawable module and is not compiled.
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
      struct NoteDelayerParams
      {
         int units = 0; // 0 measures, 1 milliseconds
         float delay = 0.25f;
         float delayMs = 100.0f;
      };

      struct NoteDelayerState
      {
         NoteHoldQueue<256> held;
         double lastBeat[128]{}; // the latest beat queued for the key
      };

      class NoteDelayerModuleAdapter : public AdapterStorage<NoteDelayerParams, NoteDelayerState>
      {
      public:
         const char* typeId() const override { return "notedelayer"; }
         const char* displayName() const override { return "Note Delayer"; }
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
