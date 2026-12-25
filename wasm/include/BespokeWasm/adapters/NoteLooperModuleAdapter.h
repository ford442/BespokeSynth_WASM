/**
 * BespokeSynth WASM - Note looper adapter
 *
 * Passes notes through and, with `write` on, records them into a loop of `bars` measures
 * locked to the transport, which then plays them back (overdub only). `mute` silences the
 * loop, or with `write` on erases the notes under the playhead. `clear` is a counter: any
 * change empties the loop. The recording lives in the runtime state: it survives Stop, not
 * a reload of the patch. Reference only: Source/NoteLooper.cpp is a drawable module and is
 * not compiled.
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
      constexpr int kNoteLooperMaxEvents = 128;
      /** Loop notes the panel is shown (4 bytes each after a 4-byte header). */
      constexpr int kNoteLooperShownEvents = (kTapDataBytes - 4) / 4;

      struct NoteLooperParams
      {
         int bars = 1;
         bool write = false;
         bool mute = false;
         int clear = 0;
      };

      struct NoteLooperState
      {
         struct Event
         {
            int pitch;
            float velocity;
            double start; // beats into the loop
            double end;
            double born; // transport beat of the note-on that recorded it
            bool open; // still held: not played back yet
         };

         Event events[kNoteLooperMaxEvents]{};
         int count = 0;
         bool held[128]{}; // keys the input holds down
         int clearSeen = 0;
         double playhead = 0.0; // beats into the loop, for the panel
         NoteOffQueue<32> offs;
      };

      class NoteLooperModuleAdapter : public AdapterStorage<NoteLooperParams, NoteLooperState>
      {
      public:
         const char* typeId() const override { return "notelooper"; }
         const char* displayName() const override { return "Note Looper"; }
         ModuleCategory category() const override { return ModuleCategory::NoteEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         bool quantizesNotesToScale() const override { return false; }
         WasmTapKind tapKind() const override { return WasmTapKind::Data; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
         /** data: count, playhead, bars, 0, then (pitch, velocity, start, length) per note. */
         void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const override;
         void stopRuntimeState(void* runtimeState) const override;
      };
   } // namespace wasm
} // namespace bespoke
