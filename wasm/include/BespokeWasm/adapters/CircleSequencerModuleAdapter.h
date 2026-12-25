/**
 * BespokeSynth WASM - Circle sequencer adapter
 *
 * Four concentric rings, each a loop of `length` steps over one measure with its own pitch,
 * rotation and offset. A ring's steps are two 16-bit masks (ring0a: steps 1-16, ring0b:
 * 17-32). Reference only: Source/CircleSequencer.cpp is a drawable module and is not
 * compiled.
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
      constexpr int kCircleRings = 4;
      constexpr int kCircleMaxSteps = 32;

      struct CircleSequencerParams
      {
         int length[kCircleRings] = { 4, 4, 4, 4 };
         int note[kCircleRings] = { 0, 1, 2, 3 };
         int rotation[kCircleRings] = {};
         float offset[kCircleRings] = {};
         int cells[kCircleRings][2] = {};
         float velocity = 0.5f;
      };

      struct CircleSequencerState
      {
         NoteOffQueue<16> offs;
      };

      class CircleSequencerModuleAdapter : public AdapterStorage<CircleSequencerParams, CircleSequencerState>
      {
      public:
         const char* typeId() const override { return "circlesequencer"; }
         const char* displayName() const override { return "Circle Sequencer"; }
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

         /** Beats a step's note lasts on a ring of `length` steps. */
         static double noteBeats(int length);
      };
   } // namespace wasm
} // namespace bespoke
