/**
 * BespokeSynth WASM - Canvas edits of note clips
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleFactory.h"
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
