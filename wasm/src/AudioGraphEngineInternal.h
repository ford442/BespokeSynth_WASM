/**
 * BespokeSynth WASM - AudioGraphEngine internals shared by its source files
 *
 * The engine is one class whose implementation is split by job:
 *   AudioGraphEngine.cpp        lifecycle, runtime state slots, stats
 *   AudioGraphEngineParams.cpp  live params, the param queue, smoothers
 *   AudioGraphScheduler.cpp     note ring, timed notes, stopped-transport folding, block pieces
 *   AudioGraphEvents.cpp        pulse and note emitters, event merging, MIDI out
 *   AudioGraphNodes.cpp         one piece: modulation and audio steps, host output
 *   AudioGraphModulation.cpp    per-parameter modulation (cables onto controls)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphEngine.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      namespace engine_detail
      {
         inline float clampFloat(float value, float minValue, float maxValue)
         {
            return std::max(minValue, std::min(maxValue, value));
         }

         /** a was queued after b, with wrap-around (serial number arithmetic). */
         inline bool seqAfter(uint32_t a, uint32_t b)
         {
            return static_cast<int32_t>(a - b) > 0;
         }

         template <typename T>
         void growTo(std::vector<T>& v, size_t size)
         {
            if (v.size() < size)
               v.resize(size);
         }
      } // namespace engine_detail

      struct AudioGraphEngine::ProcessScratch
      {
         std::array<NoteMessage, kMaxNoteRingCapacity> noteRing{};
         /** Drained from the ring, not yet due (timed) or over the per-block cap; queue order. */
         std::array<NoteMessage, kMaxPendingNotes> pending{};
         /** Notes due in the current block, sorted by offset (queue order among equal offsets). */
         std::array<BlockNote, kMaxNoteEventsPerBlock> blockNotes{};
         /** Performance notes of the piece being rendered. */
         std::array<WasmNoteEvent, kMaxNoteEventsPerBlock> midiNoteScratch{};
         std::array<WasmNoteEvent, kMaxNoteEventsPerBlock> mergedNotes{};
         std::array<WasmPulseEvent, kMaxNoteEventsPerBlock> mergedPulses{};
         std::array<MidiOutNote, kMidiOutRingCapacity> midiOutRing{};
         /** Bit c of [pitch]: a note-on reached the MIDI-out ring on channel c without its note-off. */
         std::array<uint16_t, 128> midiOutHeld{};
         /** Stopped transport, per key: bit c of [pitch] = touched / still held on channel c. */
         std::array<uint16_t, 128> stoppedTouched{};
         std::array<uint16_t, 128> stoppedHeld{};
         std::array<float, 128 * 16> stoppedVelocity{};
         std::array<ParamChange, kParamQueueCapacity> paramQueue{};
         std::array<ParamChange, kRecentParamCapacity> recentParams{};
         std::array<ParamSmoother, kMaxParamSmoothers> smoothers{};
      };

      /** One piece of a block: frames [offset, offset + numSamples) rendered with one set of notes. */
      struct AudioGraphEngine::Piece
      {
         const AudioGraphSnapshot& graph;
         const AudioProcessPlan& plan;
         int offset = 0;
         int numSamples = 0;
         float sampleRate = 44100.0f;
         float bpm = 120.0f;
         double beatStart = 0.0;
         double beatEnd = 0.0;
         double startSeconds = 0.0;
         int noteSourceCount = 0;
         int pulseSourceCount = 0;
      };

   } // namespace wasm
} // namespace bespoke
