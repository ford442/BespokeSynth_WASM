/**
 * BespokeSynth WASM - Canvas edits of note clips
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleFactory.h"
#include "BespokeWasm/NoteScheduling.h"
#include "BespokeWasm/WasmPatchState.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr size_t kImportRows = 4; // clips under each other before a new column starts
         constexpr float kImportGap = 24.0f;

         /** Takes the clip's note at `record`'s place out; false when an edit has done so already. */
         bool eraseNote(NoteClip& clip, const ClipRecord& record)
         {
            for (size_t i = firstClipNoteFrom(clip, record.start); i < clip.notes.size(); ++i)
            {
               const ClipNote& note = clip.notes[i];
               if (note.start != record.start)
                  return false;
               if (note.pitch != record.pitch || note.length != record.length)
                  continue;
               clip.notes.erase(clip.notes.begin() + static_cast<std::ptrdiff_t>(i));
               return true;
            }
            return false;
         }

         ClipNote noteOf(const ClipRecord& record, std::vector<NoteExpression>& expressions)
         {
            ClipNote note;
            note.start = record.start;
            note.length = record.length;
            note.pitch = static_cast<int16_t>(std::clamp(record.pitch, 0, 127));
            note.velocity = record.velocity;
            if (record.expressive != 0)
            {
               note.expression = static_cast<int16_t>(expressions.size());
               expressions.push_back(record.expression);
            }
            return note;
         }
      }

      void ModuleCanvas::applyClipRecords(const ClipRecord* records, int count)
      {
         if (!records || count <= 0)
            return;
         Lock lock(mMutex);
         if (!mClipsRecord)
            return;
         for (int at = 0; at < count;)
         {
            const int moduleId = records[at].moduleId;
            const auto found = mModules.find(moduleId);
            const auto before = found != mModules.end() ? found->second->noteClip() : nullptr;
            NoteClip clip = before ? *before : NoteClip{};
            // Erased first: the notes must be in order to be found, and new ones go to the end.
            std::vector<ClipNote> played;
            unsigned lost = 0;
            bool full = false;
            bool ended = false;
            for (; at < count && records[at].moduleId == moduleId && !ended; ++at)
            {
               const ClipRecord& record = records[at];
               lost += record.lost;
               ended = record.kind == ClipRecord::End;
               if (record.kind == ClipRecord::Erase)
                  eraseNote(clip, record);
               else if (record.kind != ClipRecord::Note)
                  continue;
               else if (clip.notes.size() + played.size() < kMaxClipNotes)
                  played.push_back(noteOf(record, clip.expressions));
               else
                  full = true;
            }
            if (!before)
               continue; // the module is gone
            // With Loop off and no Length, the clip grows by whole bars as it is played.
            if (found->second->getControlValue("loop") == 0.0f && found->second->getControlValue("length") <= 0.0f)
            {
               for (const ClipNote& note : played)
               {
                  if (note.start >= clip.length - kMinClipNoteBeats || note.end() > clip.length + kMinClipNoteBeats)
                     clip.length = std::ceil((note.end() - kMinClipNoteBeats) / kBeatsPerMeasure) * kBeatsPerMeasure;
               }
            }
            clip.notes.insert(clip.notes.end(), played.begin(), played.end());
            setNoteClipLocked(moduleId, std::move(clip), false);
            const auto after = found->second->noteClip();
            if (after != before)
            {
               ClipTake& take = mClipTakes[moduleId];
               if (!take.before)
                  take.before = before;
               take.after = after;
            }
            if (ended)
               commitClipTakeLocked(moduleId);
            if (mNoticeListener && full && !mClipFullTold)
               mNoticeListener(found->second->displayName() + " is full: a clip holds " + std::to_string(kMaxClipNotes) + " notes");
            if (mNoticeListener && lost > 0)
               mNoticeListener(std::to_string(lost) + (lost == 1 ? " note was" : " notes were") + " too many at once and not recorded");
            mClipFullTold = full || (mClipFullTold && !ended);
         }
      }

      void ModuleCanvas::commitClipTakeLocked(int moduleId)
      {
         const auto found = mClipTakes.find(moduleId);
         if (found == mClipTakes.end())
            return;
         ClipTake take = std::move(found->second);
         mClipTakes.erase(found);
         if (!take.after->sameNotes(*take.before))
            recordLocked(UndoCommand::setClip(moduleId, std::move(take.before), std::move(take.after)));
      }

      void ModuleCanvas::commitClipTakesLocked()
      {
         while (!mClipTakes.empty())
            commitClipTakeLocked(mClipTakes.begin()->first);
      }

      void ModuleCanvas::disarmClipsLocked()
      {
         for (const auto& [id, module] : mModules)
         {
            if (!module->noteClip() || module->getControlValue(kClipRecordControl) == 0.0f)
               continue;
            module->setControlValue(kClipRecordControl, 0.0f);
            syncModuleParamsLocked(id);
         }
      }

      std::vector<int> ModuleCanvas::importNoteClips(const std::string& json, float screenX, float screenY, float bpm)
      {
         Lock lock(mMutex);
         StateSnapshot read;
         int viewMode = 0;
         std::string error;
         const auto panel = ModuleFactory::instance().createModule("noteclip", 0);
         if (!panel || json.empty() || !deserializePatchState(json, read, viewMode, error))
            return {};

         StateSnapshot clips;
         for (StateModule& state : read.modules)
         {
            const auto notes = state.extras.find(kNoteClipProperty);
            NoteClip clip;
            if (state.type != "noteclip" || notes == state.extras.end() || !noteClipFromText(notes->second, clip))
               continue;
            const size_t index = clips.modules.size();
            if (index >= kMaxImportedClips)
               break;
            state.id = static_cast<int>(index);
            state.x = static_cast<float>(index / kImportRows) * (panel->getWidth() + kImportGap);
            state.y = static_cast<float>(index % kImportRows) * (panel->getHeight() + kImportGap);
            clips.modules.push_back(std::move(state));
         }
         if (clips.modules.empty())
            return {};

         UndoCommand step;
         if (mTransport && std::isfinite(bpm) && bpm > 0.0f)
         {
            const float before = mTransport->getBPM();
            mTransport->setBPM(bpm);
            if (mTransport->getBPM() != before)
               step.children.push_back(UndoCommand::setControl(mTransport->getId(), "bpm", before, mTransport->getBPM()));
         }
         pastePointLocked(screenX, screenY);
         return pasteSnapshotLocked(clips, canvasToWorldX(screenX), canvasToWorldY(screenY), false, std::move(step));
      }

   } // namespace wasm
} // namespace bespoke
