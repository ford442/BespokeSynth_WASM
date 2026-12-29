/**
 * BespokeSynth WASM - Recording into a note clip (audio thread)
 *
 * Follows the notes at a clip player's input while its Record is on and gives each one, once it
 * has ended, to the ClipCapture ring: where it was played in the clip, with the swing of the
 * playback taken out and no quantize applied. The UI thread puts them into the clip.
 *
 * Every note gets an end: its key's release, the loop point, Record or Play going off, a stop or
 * a jump of the transport, a new region. A key pressed just before the loop point keeps its
 * length, because quantize may move it to the start of the next pass.
 *
 * A finished note is held back until the clip would have played it: quantize can put a note
 * later than its key, and it would sound twice.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/adapters/NoteClipModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      class ClipRecorder
      {
      public:
         ClipRecorder(NoteClipState& state, int moduleId, ClipCapture* capture)
         : mState(state)
         , mModuleId(moduleId)
         , mCapture(capture)
         {
         }

         /** Before the player takes over new controls: ends what they and a jump cut off. */
         void settle(const ClipRegion& region, double now);
         /** After it: Record and its mode as they are now. */
         void follow(const NoteClipParams& params, double now);
         void input(const NoteClipParams& params, const WasmNoteEvent& in, double beat);
         /** The piece ended at `now`: cuts notes at the loop point and sends the finished ones. */
         void finish(double now);
         /** The transport stops: ends the take and sends all of it. */
         void stop();
         /** Replace passed over a note of the clip. */
         void erase(const ClipNote& note);

      private:
         void begin(const NoteClipParams& params, const WasmNoteEvent& in, double beat);
         void end(NoteClipState::TakeNote& note, double beat);
         void endAll(double beat);
         void send(const NoteClipState::TakeNote& note);
         NoteClipState::TakeNote* held(const WasmNoteEvent& in);
         /** Played less than half a quantize step before the loop point. */
         bool isLate(const NoteClipState::TakeNote& note) const;

         NoteClipState& mState;
         int mModuleId;
         ClipCapture* mCapture;
      };

   } // namespace wasm
} // namespace bespoke
