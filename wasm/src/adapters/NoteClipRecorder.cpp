/**
 * BespokeSynth WASM - Recording into a note clip
 */

#include "NoteClipRecorder.h"

#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr double kNever = NoteClipState::kNever;
         constexpr int kReplace = 1;
      }

      void ClipRecorder::settle(const ClipRegion& region, double now)
      {
         if (!mState.started)
            return;
         const ClipRegion& before = mState.region;
         if (mState.jumpedTo(now))
         {
            endAll(mState.nextBeat);
            for (int i = 0; i < mState.takeCount; ++i)
               mState.take[i].due = now;
            mState.eraseFrom = kNever;
            return;
         }
         // A part that does not loop may grow under the take: nothing in it moves.
         if (region.start != before.start || region.loop != before.loop ||
             (region.loop && region.length != before.length))
            endAll(now);
      }

      void ClipRecorder::follow(const NoteClipParams& params, double now)
      {
         const bool on = params.record && mCapture;
         if (mState.recording && !on)
            endAll(now);
         mState.recording = on;
         mState.takeOpen = mState.takeOpen || on;
         const bool replace = on && params.recordMode == kReplace;
         if (replace && !mState.replacing)
         {
            // Once round the loop; after that the take is added to.
            mState.eraseFrom = std::max(now, mState.launchBeat);
            mState.eraseUntil = mState.region.loop ? mState.eraseFrom + mState.region.length : kNever;
         }
         else if (!replace)
         {
            mState.eraseFrom = kNever;
         }
         mState.replacing = replace;
      }

      void ClipRecorder::input(const NoteClipParams& params, const WasmNoteEvent& in, double beat)
      {
         if (isPitchBendEvent(in) || (mState.takeCount == 0 && !mState.recording))
            return;
         if (isExpressionEvent(in))
         {
            for (int i = 0; i < mState.takeCount; ++i)
            {
               NoteClipState::TakeNote& note = mState.take[i];
               if (note.due == kNever && note.noteId == in.noteId && in.noteId != 0)
                  note.expression.pressure = std::max(note.expression.pressure, in.expression.pressure);
            }
            return;
         }
         if (NoteClipState::TakeNote* note = held(in))
            end(*note, beat); // its release, or the key again without one
         if (in.isNoteOn && in.velocity > 0.0f && mState.recording)
            begin(params, in, beat);
      }

      void ClipRecorder::begin(const NoteClipParams& params, const WasmNoteEvent& in, double beat)
      {
         const ClipRegion& region = mState.region;
         const NoteClipState::Place place = mState.placeAt(beat);
         const double since = beat - mState.launchBeat;
         // Loop off and no Length: the clip grows with what is played.
         const bool grows = !region.loop && region.length > 0.0 && params.length <= 0.0f && mState.running && since >= -kBeatSlack;
         if ((!place.inside && !grows) || beat >= mState.stopBeat - kBeatSlack)
            return;
         const int pitch = in.pitch - params.transpose; // so that the clip plays what was heard
         const double start = region.start + unswungBeat(region, place.x);
         if (pitch < 0 || pitch > 127 || start > kMaxClipBeats - kMinClipNoteBeats)
            return;
         if (mState.takeCount == NoteClipState::kMaxTakeNotes)
         {
            mCapture->noteLost();
            return;
         }
         NoteClipState::TakeNote& note = mState.take[mState.takeCount++];
         note = {};
         note.passBeat = mState.launchBeat + static_cast<double>(place.pass) * region.length;
         note.start = start;
         note.due = kNever;
         note.velocity = in.velocity;
         note.pitch = static_cast<int16_t>(pitch);
         note.key = static_cast<int16_t>(in.pitch);
         note.channel = in.channel;
         note.noteId = in.noteId;
         note.expression = in.expression;
      }

      NoteClipState::TakeNote* ClipRecorder::held(const WasmNoteEvent& in)
      {
         for (int i = 0; i < mState.takeCount; ++i)
         {
            NoteClipState::TakeNote& note = mState.take[i];
            if (note.due == kNever && note.key == in.pitch && note.noteId == in.noteId && note.channel == in.channel)
               return &note;
         }
         return nullptr;
      }

      bool ClipRecorder::isLate(const NoteClipState::TakeNote& note) const
      {
         const ClipRegion& region = mState.region;
         return region.start + region.length - note.start < 0.5 * region.quantizeGrid;
      }

      void ClipRecorder::end(NoteClipState::TakeNote& note, double beat)
      {
         const ClipRegion& region = mState.region;
         const double into = std::max(0.0, beat - note.passBeat);
         double x = 0.0;
         if (!region.loop || into <= region.length - kBeatSlack)
            x = unswungBeat(region, into);
         else if (isLate(note)) // on into the next pass, for a whole one at most
            x = region.length + unswungBeat(region, std::min(into - region.length, note.start - region.start));
         else
            x = region.length;
         note.length = std::max(kMinClipNoteBeats, region.start + x - note.start);

         const ClipNotePlace place = placeClipNote(region, note.start, note.start + note.length);
         double played = place.to + (place.nextPass ? region.length : 0.0);
         if (!region.loop) // it may be the note that makes the clip longer: no later than this
            played = x + region.reach() + 0.5 * region.swing * region.grid;
         note.due = std::max(beat, note.passBeat + played);
      }

      void ClipRecorder::endAll(double beat)
      {
         for (int i = 0; i < mState.takeCount; ++i)
         {
            if (mState.take[i].due == kNever)
               end(mState.take[i], beat);
         }
      }

      void ClipRecorder::finish(double now)
      {
         if (mState.stopBeat <= now + kBeatSlack)
            endAll(mState.stopBeat);
         const ClipRegion& region = mState.region;
         for (int i = mState.takeCount - 1; i >= 0; --i)
         {
            NoteClipState::TakeNote& note = mState.take[i];
            const double over = now - note.passBeat - region.length;
            if (note.due == kNever && region.loop && over >= -kBeatSlack &&
                (!isLate(note) || over >= note.start - region.start))
               end(note, now);
            if (note.due > now + kBeatSlack)
               continue;
            send(note);
            note = mState.take[--mState.takeCount];
         }
         if (!mState.recording && mState.takeOpen && mState.takeCount == 0)
            stop();
      }

      void ClipRecorder::stop()
      {
         endAll(mState.nextBeat);
         for (int i = 0; i < mState.takeCount; ++i)
            send(mState.take[i]);
         mState.takeCount = 0;
         mState.recording = false;
         mState.replacing = false;
         mState.eraseFrom = kNever;
         if (!mState.takeOpen || !mCapture)
            return;
         mState.takeOpen = false;
         ClipRecord record;
         record.moduleId = mModuleId;
         record.kind = ClipRecord::End;
         mCapture->push(record);
      }

      void ClipRecorder::send(const NoteClipState::TakeNote& note)
      {
         if (!mCapture)
            return;
         ClipRecord record;
         record.moduleId = mModuleId;
         record.start = note.start;
         record.length = note.length;
         record.pitch = note.pitch;
         record.velocity = note.velocity;
         record.expression = note.expression;
         record.expressive = note.noteId != 0 ? 1 : 0;
         mCapture->push(record);
      }

      void ClipRecorder::erase(const ClipNote& note)
      {
         if (!mCapture)
            return;
         ClipRecord record;
         record.moduleId = mModuleId;
         record.kind = ClipRecord::Erase;
         record.start = note.start;
         record.length = note.length;
         record.pitch = note.pitch;
         record.velocity = note.velocity;
         mCapture->push(record);
      }
   } // namespace wasm
} // namespace bespoke
