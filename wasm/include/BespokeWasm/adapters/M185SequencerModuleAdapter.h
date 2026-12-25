/**
 * BespokeSynth WASM - M185 sequencer adapter
 *
 * Eight stages, each a pitch held for `pulses` clock ticks (0 skips it) with a gate style:
 * repeat (a note per tick), once (one tick long), hold (one note for the whole stage) or
 * rest. It runs on the transport at `interval`; a cable at its Clock input replaces the
 * transport, and only pulses step it. Reference only: Source/M185Sequencer.cpp is a drawable
 * module and is not compiled.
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
      constexpr int kM185Stages = 8;

      struct M185SequencerParams
      {
         int interval = 7;
         int pitch[kM185Stages] = { 48, 51, 53, 55, 58, 60, 55, 53 };
         int pulses[kM185Stages] = { 1, 1, 1, 1, 1, 1, 1, 1 };
         int gate[kM185Stages] = {};
      };

      struct M185SequencerState
      {
         int stage = 0;
         int tick = 0; // ticks already spent in the stage
         int sounding = -1; // pitch, or -1
      };

      class M185SequencerModuleAdapter : public AdapterStorage<M185SequencerParams, M185SequencerState>
      {
      public:
         const char* typeId() const override { return "m185sequencer"; }
         const char* displayName() const override { return "M185 Sequencer"; }
         ModuleCategory category() const override { return ModuleCategory::Pulse; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteSource; }
         // Pitches are the ones set on the panel, as on the desktop.
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void emitNotesForBeatRange(void* runtimeState,
                                    const void* params,
                                    double beatStart,
                                    double beatEnd,
                                    WasmNoteEvent* outNotes,
                                    int maxNotes,
                                    int& outCount,
                                    const WasmPulseEvent* pulses,
                                    int pulseCount) const override;
         void stopRuntimeState(void* runtimeState) const override;

         /** Beats between transport ticks for an `interval` choice; 0 for "none". */
         static double intervalBeats(int interval);

      private:
         static void step(M185SequencerState& state, const M185SequencerParams& params, float velocity, double beat, NoteWriter& writer);
      };
   } // namespace wasm
} // namespace bespoke
