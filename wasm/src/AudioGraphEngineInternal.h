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
 *   AudioGraphScenes.cpp        snapshots modules: recalls, morphs, the XY pad
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cmath>
#include <limits>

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
         /** followInputNotes and followOutputNotes: the note-offs the engine adds. */
         std::array<WasmNoteEvent, kMaxNoteEventsPerBlock> endedNotes{};
         std::array<WasmPulseEvent, kMaxNoteEventsPerBlock> mergedPulses{};
         std::array<MidiOutNote, kMidiOutRingCapacity> midiOutRing{};
         ClipCapture clipCapture; // drainClipRecords reads it
         /** Bit c of [pitch]: a note-on reached the MIDI-out ring on channel c without its note-off. */
         std::array<uint16_t, 128> midiOutHeld{};
         /** The emitter that played [pitch * 16 + channel] last (-1: the performance). */
         std::array<int32_t, 128 * 16> midiOutOwner{};
         /** The same for notes with a note id (mMidiOutGestureCount used). */
         std::array<MidiOutGestureNote, kMaxMidiOutGestureNotes> midiOutGestures{};
         /** Stopped transport, per key: bit c of [pitch] = touched / still held on channel c. */
         std::array<uint16_t, 128> stoppedTouched{};
         std::array<uint16_t, 128> stoppedHeld{};
         std::array<float, 128 * 16> stoppedVelocity{};
         /**
          * Per gesture: a note-on still held, a note-off for a note that began before the stop, or
          * new expression for one that is still down (mStoppedGestureCount used).
          */
         std::array<NoteMessage, kMaxStoppedGestures> stoppedGestures{};
         /** Expression waiting for its control-period boundary, in queue order. */
         std::array<NoteMessage, kMaxPendingExpressions> pendingExpressions{};
         std::array<BlockNote, kMaxBlockExpressions> blockExpressions{};
         std::array<ParamChange, kParamQueueCapacity> paramQueue{};
         std::array<ParamChange, kRecentParamCapacity> recentParams{};
         std::array<ParamSmoother, kMaxParamSmoothers> smoothers{};
         /** mPieceRampCount used; prepareScenes makes room for the controls snapshots modules move. */
         std::vector<PieceRamp> pieceRamps = std::vector<PieceRamp>(kMaxParamSmoothers);
         std::array<SceneEvent, kMaxSceneEvents> sceneEvents{}; // mSceneEventCount used, by frame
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
         /**
          * Events delivered to steps: those whose frameOffset (relative to the piece the emitters
          * ran over) is in [eventFrom, eventTo). Emitters see every event of their piece.
          */
         int eventFrom = 0;
         int eventTo = std::numeric_limits<int>::max();
      };

      namespace engine_detail
      {
         /** The first of `numSamples` frames over [beatStart, beatEnd) at or after `beat` (clamped). */
         inline int frameOfBeat(double beatStart, double beatEnd, int numSamples, double beat)
         {
            const double span = beatEnd - beatStart;
            if (!(span > 0.0) || !(beat > beatStart) || numSamples <= 0)
               return 0;
            const double frame = std::ceil((beat - beatStart) / span * static_cast<double>(numSamples) - 1.0e-6);
            return frame >= static_cast<double>(numSamples - 1) ? numSamples - 1 : static_cast<int>(frame);
         }
      }

   } // namespace wasm
} // namespace bespoke
