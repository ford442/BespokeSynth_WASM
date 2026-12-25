/**
 * BespokeSynth WASM - Chord displayer adapter
 *
 * Names the chord held in the note path, with the desktop's shapes and wording. Reference
 * only: Source/ChordDisplayer.cpp and ChordDatabase.cpp are tied to the desktop globals and
 * are not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include <cstdint>
#include <string>

namespace bespoke
{
   namespace wasm
   {
      struct ChordDisplayerState
      {
         uint8_t held[128]{};
         int root = 0;
         int mode = 6; // the graph Scale, for the chord's degree
      };

      /** Most held notes a chord is named from. */
      constexpr int kChordMaxNotes = 12;

      class ChordDisplayerModuleAdapter : public AdapterStorage<NoAdapterStorage, ChordDisplayerState>
      {
      public:
         const char* typeId() const override { return "chorddisplayer"; }
         const char* displayName() const override { return "Chord Displayer"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         WasmTapKind tapKind() const override { return WasmTapKind::Data; }
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override { return {}; }
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         // Notes pass through; the panel names the held ones.
         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
         /** Data: [count][root][mode][pitches, lowest first]. */
         void writeTapData(const void* runtimeState, const void* params, uint8_t* data) const override;

         /**
          * The desktop's name for `count` ascending pitches: "None" under three notes, else every
          * close voicing that matches ("C maj7 (1inv) (I)", joined by "; "), else "Unknown". `root`
          * and `mode` are the graph Scale, for the roman numeral.
          */
         static std::string chordName(const int* pitches, int count, int root, int mode);
      };
   } // namespace wasm
} // namespace bespoke
