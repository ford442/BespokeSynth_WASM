/**
 * BespokeSynth WASM - Note latch adapter
 *
 * The first press of a key starts its note and the next press of the same key ends it;
 * releasing keys does nothing. Stopping the transport forgets what was latched. Reference
 * only: Source/NoteLatch.cpp is a drawable module and is not compiled.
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
      struct NoteLatchParams
      {
      };

      struct NoteLatchState
      {
         bool latched[128]{};
         int channel[128]{};
         int noteId[128]{};
      };

      class NoteLatchModuleAdapter : public AdapterStorage<NoteLatchParams, NoteLatchState>
      {
      public:
         const char* typeId() const override { return "notelatch"; }
         const char* displayName() const override { return "Note Latch"; }
         ModuleCategory category() const override { return ModuleCategory::NoteEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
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
