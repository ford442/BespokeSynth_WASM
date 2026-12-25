/**
 * BespokeSynth WASM - Play sequencer adapter
 *
 * A 16-lane drum grid of up to 64 steps (lane i plays pitch i). Notes on pitches 0-15 play
 * a lane at its next step; with `write` they are also written into the grid, and a muted
 * lane is erased as the playhead passes. A lane's steps are four 16-bit masks (lane0a ..
 * lane0d). What the audio side writes reaches the panel through the module tap, which puts
 * it in the controls; until it arrives it plays from the state. Reference only:
 * Source/PlaySequencer.cpp is a drawable module and is not compiled.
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
      constexpr int kPlaySequencerLanes = 16;
      constexpr int kPlaySequencerMaxSteps = 64;

      struct PlaySequencerParams
      {
         int interval = 4; // 16n
         int measures = 0; // 1, 2, 4, 8, 16
         bool write = false;
         bool noteRepeat = false;
         bool sustain = false;
         float velocity = 1.0f;
         int mutes = 0;
         int cells[kPlaySequencerLanes][4] = {};
      };

      struct PlaySequencerState
      {
         uint64_t written[kPlaySequencerLanes]{}; // cells recorded that the controls do not have yet
         uint64_t erased[kPlaySequencerLanes]{}; // cells erased that the controls still have
         float pending[kPlaySequencerLanes]{}; // input velocity waiting for the next step
         bool sustaining[kPlaySequencerLanes]{};
         NoteOffQueue<32> offs;
      };

      class PlaySequencerModuleAdapter : public AdapterStorage<PlaySequencerParams, PlaySequencerState>
      {
      public:
         const char* typeId() const override { return "playsequencer"; }
         const char* displayName() const override { return "Play Sequencer"; }
         ModuleCategory category() const override { return ModuleCategory::Pulse; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         // Pitches are lane numbers.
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
         /** data: 16 written masks then 16 erased masks, 8 little-endian bytes each. */
         void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const override;
         void stopRuntimeState(void* runtimeState) const override;

         /** Steps in the loop for the interval and measures choices (at most 64). */
         static int stepCount(const PlaySequencerParams& params);
         static int stepsPerMeasure(int interval);
         static uint64_t laneMask(const PlaySequencerParams& params, int lane);
      };
   } // namespace wasm
} // namespace bespoke
