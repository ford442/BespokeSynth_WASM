/**
 * BespokeSynth WASM - Slider sequencer adapter
 *
 * Eight lines, each a note at a free position (`time`, 0..1) in a cycle of one measure
 * divided by `division`. A line with velocity 0 is off; its note lasts a 16th. Reference
 * only: Source/SliderSequencer.cpp is a drawable module and is not compiled.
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
      constexpr int kSliderSequencerLines = 8;

      struct SliderSequencerParams
      {
         int division = 1;
         float time[kSliderSequencerLines] = { 0.0f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f };
         float velocity[kSliderSequencerLines] = { 0.6f, 0.0f, 0.6f, 0.0f, 0.6f, 0.0f, 0.6f, 0.0f };
         int note[kSliderSequencerLines] = { 48, 51, 55, 58, 60, 63, 67, 70 };
      };

      struct SliderSequencerState
      {
         NoteOffQueue<16> offs;
      };

      class SliderSequencerModuleAdapter : public AdapterStorage<SliderSequencerParams, SliderSequencerState>
      {
      public:
         const char* typeId() const override { return "slidersequencer"; }
         const char* displayName() const override { return "Slider Sequencer"; }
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
