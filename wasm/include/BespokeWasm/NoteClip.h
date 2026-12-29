/**
 * BespokeSynth WASM - Note clips
 *
 * A NoteClip is a list of notes on a beat axis: chords, any length, off the grid. It is data,
 * not controls: a module that plays one (`noteclip`) holds a shared pointer to it, and an edit
 * replaces the whole clip. Nothing changes a published clip, so the audio thread, the undo
 * stack and an offline render read the same object without a lock.
 *
 * Its way to the engine (docs/wasm/audio.md#note-clips): Module::noteClip -> the snapshot's
 * `clips` list, which keeps it alive -> a plain pointer in the module's params block
 * (WasmModuleAdapter::clipSlot), which the adapter reads. ModuleCanvas::setModuleNoteClip
 * swaps one clip of a published snapshot without compiling the graph again.
 *
 * Clips come from files people exchange, so every way in goes through normalizeNoteClip or,
 * for snapshot bytes, noteClipIsNormal.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteExpression.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      constexpr size_t kMaxClipNotes = 16384;
      /** Longest clip, and the last beat a note may end on (over two hours at 120 bpm). */
      constexpr double kMaxClipBeats = 16384.0;
      constexpr double kMinClipBeats = 1.0 / 16.0;
      constexpr double kDefaultClipBeats = 16.0;
      /** A shorter note is stretched to this: a note-on and its note-off never share a beat. */
      constexpr double kMinClipNoteBeats = 1.0 / 960.0;

      struct ClipNote
      {
         double start = 0.0; // beats from the clip's start
         double length = 1.0; // beats
         float velocity = 0.8f; // above 0, up to 1
         int16_t pitch = 60; // MIDI pitch
         /** Index into NoteClip::expressions, or -1. */
         int16_t expression = -1;

         double end() const { return start + length; }
         bool operator==(const ClipNote&) const = default;
      };
      static_assert(std::is_trivially_copyable_v<ClipNote> && sizeof(ClipNote) == 24, "ClipNote crosses the wire verbatim");
      static_assert(kMaxClipNotes <= 32768, "ClipNote::expression indexes one entry per note");

      struct NoteClip
      {
         /** Where the clip ends, in beats. Notes that start at or past it are kept, but not played. */
         double length = kDefaultClipBeats;
         std::vector<ClipNote> notes; // by start, then pitch
         std::vector<NoteExpression> expressions; // one per note that has expression, in note order

         // Set by makeNoteClip:
         /** Different for every clip made, so an engine sees that a clip changed. */
         uint32_t revision = 0;
         /** The longest note, which bounds a search for the notes that cover a beat. */
         double maxNoteLength = 0.0;

         /** The same music; `revision` does not count. */
         bool sameNotes(const NoteClip& other) const
         {
            return length == other.length && notes == other.notes && expressions == other.expressions;
         }
      };

      /**
       * Puts `clip` in the form above: drops notes that are not finite, off the beat axis, outside
       * the MIDI range or silent, clamps the rest, sorts them and keeps the first kMaxClipNotes.
       */
      void normalizeNoteClip(NoteClip& clip);
      /** Whether `clip` already is in that form (a snapshot from another WASM instance). */
      [[nodiscard]] bool noteClipIsNormal(const NoteClip& clip);
      /** Normalizes `clip` and freezes it with a revision of its own. */
      [[nodiscard]] std::shared_ptr<const NoteClip> makeNoteClip(NoteClip clip);

      /** Index of the first note that starts at or after `beat`. */
      [[nodiscard]] size_t firstClipNoteFrom(const NoteClip& clip, double beat);

      // --- Text form: patch JSON keeps it as the module's "clip" string (NoteClipText.cpp, UI only) ---

      /** The string property that holds a module's clip. */
      constexpr const char* kNoteClipProperty = "clip";
      /** The control of a `noteclip` that arms it for recording. */
      constexpr const char* kClipRecordControl = "record";

      /**
       * {"length":16,"notes":[[start,length,pitch,velocity],...]}, with bend, pressure and slide
       * after the velocity of a note that has expression. Every number reads back exactly.
       */
      [[nodiscard]] std::string noteClipToText(const NoteClip& clip);
      /**
       * Reads that form into `clip` (normalized). False, leaving `clip` alone, when `text` is not a
       * clip; a note that makes no sense inside one is dropped.
       */
      [[nodiscard]] bool noteClipFromText(const std::string& text, NoteClip& clip);

   } // namespace wasm
} // namespace bespoke
