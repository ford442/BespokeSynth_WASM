/**
 * BespokeSynth WASM - Which notes are down, for a module with one envelope (header-only)
 *
 * The adsr and envelope modules gate one envelope from many keys: it opens with the first note and
 * closes with the last note-off. A note is a pitch and a note id (two fingers on one pitch are two
 * notes, NoteExpression.h).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/WasmModuleAdapter.h"
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {

      class HeldNotes
      {
      public:
         enum class Change : uint8_t
         {
            None, // not a note, or a note-off for one that was not down
            Pressed, // a note-on; another note may be down already
            Lifted, // a note-off that leaves another note down
            LastLifted, // the note-off that leaves none
         };

         /** Applies one event. A note-on with velocity 0 is a note-off, as in MIDI. */
         Change apply(const WasmNoteEvent& note)
         {
            if (!isNoteEvent(note) || note.pitch < 0 || note.pitch >= kPitches)
               return Change::None;
            const int index = find(note.pitch, note.noteId);
            if (note.isNoteOn && note.velocity > 0.0f)
            {
               if (index < 0 && mCount < kMaxHeld)
                  mHeld[mCount++] = { note.pitch, note.noteId };
               return Change::Pressed;
            }
            if (index < 0)
               return Change::None;
            mHeld[index] = mHeld[--mCount];
            return mCount == 0 ? Change::LastLifted : Change::Lifted;
         }

         int count() const { return mCount; }
         void clear() { mCount = 0; }

         /**
          * True when the module's note cables changed since the last block while notes were down
          * (WasmAudioProcessContext::noteSourceKey): their note-offs will not come, so they are
          * forgotten and the caller releases.
          */
         bool sourceChanged(uint32_t noteSourceKey)
         {
            if (noteSourceKey == mSourceKey)
               return false;
            mSourceKey = noteSourceKey;
            const bool wereHeld = mCount > 0;
            clear();
            return wereHeld;
         }

      private:
         static constexpr int kPitches = 128;
         /** Every pitch at once plus a few doubled by gestures; past that a note is not tracked. */
         static constexpr int kMaxHeld = 160;

         struct Held
         {
            int pitch = 0;
            int noteId = 0;
         };

         int find(int pitch, int noteId) const
         {
            for (int i = 0; i < mCount; ++i)
            {
               if (mHeld[i].pitch == pitch && mHeld[i].noteId == noteId)
                  return i;
            }
            return -1;
         }

         Held mHeld[kMaxHeld]{};
         int mCount = 0;
         uint32_t mSourceKey = 0;
      };

   } // namespace wasm
} // namespace bespoke
