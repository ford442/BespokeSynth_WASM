/**
 * BespokeSynth WASM - Per-note expression (pitch bend, pressure, slide)
 *
 * A performed note carries a note id: one gesture (a finger on an MPE controller, a pointer on
 * the on-screen keyboard) from its note-on until its note-off. A NoteExpression event names that
 * id, not a pitch or a MIDI channel, so it finds every note the gesture made, however the note
 * processors transposed or multiplied it. Id 0 is a note without expression (sequencers, QWERTY,
 * plain MIDI): nothing here changes how it sounds.
 *
 * Expression is performance data. It travels with the notes (engine queue, worklet events ring)
 * and never enters a snapshot, a patch or the undo stack. A note recorded into a clip keeps one set
 * of values (NoteClip::expressions), and starts at them when the clip plays it.
 *
 * The fields are normalized floats rather than MIDI 1.0 numbers so MIDI 2.0 can map onto them
 * without a format change: UMP messages address (channel, note number), which a UMP input would
 * resolve to the id it gave that note-on, as the MPE decoder does with a member channel
 * (src/mpe/mpeInput.ts):
 *   per-note pitch bend (0x6), or registered per-note controller 3 (pitch 7.25)  -> pitchBend
 *   poly pressure (0xA), 32 bit                                                  -> pressure
 *   registered per-note controller 74 (brightness / timbre), 32 bit              -> slide
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {

      struct NoteExpression
      {
         /**
          * Semitones (100 cents) from the note's own pitch as the Scale module tunes it. Not scale
          * steps: a controller's bend range is set in semitones, so a slide of one key width stays in
          * tune with 12-TET instruments, and in any other tuning a bend is the same musical interval
          * from every key (pitchBendRatio, docs/wasm/audio.md#per-note-expression).
          */
         float pitchBend = 0.0f;
         /** 0 (finger resting) .. 1 (full pressure). */
         float pressure = 0.0f;
         /** 0 .. 1 along the key (MPE timbre, CC74). */
         float slide = 0.0f;

         bool operator==(const NoteExpression&) const = default;
      };

      /** The gesture a held note belongs to, and the expression it has reached. */
      struct NoteGesture
      {
         int noteId = 0;
         NoteExpression expression{};
      };

      /** Ids are 1..kMaxNoteId: 23 bits, so one packs with a record type into a positive int32. */
      constexpr int kMaxNoteId = 0x7fffff;
      /** MPE allows a member-channel range of 96 semitones; a larger bend is clamped. */
      constexpr float kMaxExpressionBend = 96.0f;

      /** Pressure and slide as two 16-bit fractions: one word of a worklet event or MIDI-out record. */
      [[nodiscard]] inline uint32_t packPressureSlide(const NoteExpression& expression)
      {
         const auto unit = [](float value)
         {
            return static_cast<uint32_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 65535.0f));
         };
         return unit(expression.pressure) | (unit(expression.slide) << 16);
      }

      [[nodiscard]] inline NoteExpression unpackExpression(float pitchBend, uint32_t pressureSlide)
      {
         return { pitchBend, static_cast<float>(pressureSlide & 0xffffu) / 65535.0f,
                  static_cast<float>(pressureSlide >> 16) / 65535.0f };
      }

      /**
       * Expression from outside the engine: finite, in range and at the wire's resolution, so the UI
       * module's engine and the worklet engine play the same values.
       */
      [[nodiscard]] inline NoteExpression sanitizeExpression(NoteExpression expression)
      {
         const auto finite = [](float value)
         {
            return std::isfinite(value) ? value : 0.0f;
         };
         expression.pressure = finite(expression.pressure);
         expression.slide = finite(expression.slide);
         const float bend = std::clamp(finite(expression.pitchBend), -kMaxExpressionBend, kMaxExpressionBend);
         return unpackExpression(bend, packPressureSlide(expression));
      }

      /** An id the engine accepts, or 0 (a note without expression). */
      [[nodiscard]] constexpr int sanitizeNoteId(int noteId)
      {
         return noteId > 0 && noteId <= kMaxNoteId ? noteId : 0;
      }

   } // namespace wasm
} // namespace bespoke
