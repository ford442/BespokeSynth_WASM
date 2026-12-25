/**
 * BespokeSynth WASM - Euclidean sequencer adapter
 *
 * Four rings, each spreading `onsets` hits as evenly as possible over `steps` of one
 * measure, turned by `rotation` and shifted by `offset` (a fraction of a measure; positive
 * plays earlier). The first output carries every ring; "Ring 1".."Ring 4" carry one each.
 * Reference only: Source/EuclideanSequencer.cpp is a drawable module and is not compiled.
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
      constexpr int kEuclideanRings = 4;
      constexpr int kEuclideanMaxSteps = 32;

      struct EuclideanSequencerParams
      {
         int steps[kEuclideanRings] = { 4, 12, 8, 10 };
         int onsets[kEuclideanRings] = { 4, 2, 4, 2 };
         int rotation[kEuclideanRings] = { 0, 3, 1, 2 };
         int note[kEuclideanRings] = { 48, 55, 60, 64 };
         float offset[kEuclideanRings] = {};
         bool shortNotes = false;
         float velocity = 0.5f;
      };

      struct EuclideanSequencerState
      {
         NoteOffQueue<16> offs;
      };

      class EuclideanSequencerModuleAdapter : public AdapterStorage<EuclideanSequencerParams, EuclideanSequencerState>
      {
      public:
         const char* typeId() const override { return "euclideansequencer"; }
         const char* displayName() const override { return "Euclidean Sequencer"; }
         ModuleCategory category() const override { return ModuleCategory::Pulse; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteSource; }
         // Pitches are the ones set on the panel, as on the desktop.
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;
         bool firstNoteOutputCarriesAll() const override { return true; }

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

         /**
          * Whether step `step` (0 .. steps-1) of a ring is a hit: `onsets` spread evenly over
          * `steps`, starting on a hit and then turned left by `rotation`.
          */
         static bool isHit(int steps, int onsets, int rotation, int step);
      };
   } // namespace wasm
} // namespace bespoke
