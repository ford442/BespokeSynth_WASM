/**
 * BespokeSynth WASM - Polyrhythms adapter
 *
 * Eight rows that each divide one measure into their own number of steps (1-36), so rows of
 * different lengths play against each other. A note lasts one step of its row. A row's steps
 * are three 16-bit masks (row0a: steps 1-16, row0b: 17-32, row0c: 33-36). Reference only:
 * Source/PolyRhythms.cpp is a drawable module and is not compiled.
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
      constexpr int kPolyrhythmRows = 8;
      constexpr int kPolyrhythmMaxSteps = 36;

      struct PolyrhythmsParams
      {
         int length[kPolyrhythmRows] = { 4, 4, 4, 4, 4, 4, 4, 4 };
         int note[kPolyrhythmRows] = { 0, 1, 2, 3, 4, 5, 6, 7 };
         int cells[kPolyrhythmRows][3] = {};
         float velocity = 1.0f;
      };

      struct PolyrhythmsState
      {
         NoteOffQueue<32> offs;
      };

      class PolyrhythmsModuleAdapter : public AdapterStorage<PolyrhythmsParams, PolyrhythmsState>
      {
      public:
         const char* typeId() const override { return "polyrhythms"; }
         const char* displayName() const override { return "Polyrhythms"; }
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
      };
   } // namespace wasm
} // namespace bespoke
