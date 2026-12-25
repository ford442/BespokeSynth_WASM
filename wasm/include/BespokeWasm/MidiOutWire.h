/**
 * BespokeSynth WASM - Graph notes on their way to the MIDI output
 *
 * The record both engines hand the host (bespoke_drain_graph_notes and the worklet's MIDI-out
 * ring), kMidiOutWords int32 words. Mirrored by unpackGraphNote in src/app/graphMidiOut.ts.
 *
 *   0  pitch | velocity (0-127) << 8 | channel << 16 | isNoteOn << 20 | isExpression << 21
 *   1  note id of the gesture, 0 for a note without expression
 *   2  pitch bend, semitones (float bits)
 *   3  packPressureSlide
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphEngine.h"
#include <algorithm>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      constexpr int kMidiOutWords = 4;

      inline void packMidiOutNote(const AudioGraphEngine::MidiOutNote& note, int* out)
      {
         const int velocity = std::clamp(static_cast<int>(note.velocity * 127.0f + 0.5f), 0, 127);
         out[0] = (note.pitch & 0x7F) | (velocity << 8) | ((note.channel & 0xF) << 16) |
                  ((note.isNoteOn ? 1 : 0) << 20) | ((note.isExpression ? 1 : 0) << 21);
         out[1] = note.noteId;
         std::memcpy(&out[2], &note.expression.pitchBend, sizeof(int));
         out[3] = static_cast<int>(packPressureSlide(note.expression));
      }

      /** Pops up to `maxEvents` captured notes into `out` (kMidiOutWords each); returns how many. */
      inline int drainMidiOutPacked(AudioGraphEngine& engine, int* out, int maxEvents)
      {
         AudioGraphEngine::MidiOutNote notes[64];
         const int got = engine.drainMidiOut(notes, std::min(maxEvents, 64));
         for (int i = 0; i < got; ++i)
            packMidiOutNote(notes[i], out + static_cast<size_t>(i) * kMidiOutWords);
         return got;
      }

   } // namespace wasm
} // namespace bespoke
