/**
 * BespokeSynth WASM - Canvas UI of the note clip player
 *
 * The panel owns the clip on the UI side (ModuleCanvas::setModuleNoteClip replaces it) and
 * draws all of it above the generated sliders: the part that plays is lit, and dragging over
 * the notes chooses it.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/adapters/NoteClipModuleAdapter.h"
#include "BespokeWasm/modules/SequencerPanels.h"

#include <memory>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      class NoteClipModule : public GridPanelModule
      {
      public:
         NoteClipModule(int id, const WasmModuleAdapter& adapter);

         std::shared_ptr<const NoteClip> noteClip() const override { return mClip; }
         void setNoteClip(std::shared_ptr<const NoteClip> clip) override;
         void setStringProperty(const std::string& name, const std::string& value) override;
         std::string getStringProperty(const std::string& name) const override;
         std::vector<std::string> stringPropertyNames() const override { return { kNoteClipProperty }; }

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

         /** What plays, as Start and Length set it. */
         ClipRegion region() const;
         /** Clip beats, from the last tap; below 0 while the clip does not run. */
         double playhead() const;
         bool isRecording() const { return mLive.recording != 0; }
         /** Whether a world point is on "Edit notes", which opens the piano roll. */
         bool editButtonAt(float worldX, float worldY) const;

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;
         bool pressHeader(float x, float y) override;
         void dragHeader(float x, float y) override;

      private:
         /** Notes of one row that touch, drawn as one box. */
         struct Bar
         {
            int row;
            int from; // columns
            int to;
            float velocity;
         };

         /** Beats across the panel: the clip, and the region where that is longer. */
         double shownBeats() const;
         /** The beat line nearest to `x` of the header. */
         double beatAt(float x) const;
         /** Recomputes mBars when the clip or shownBeats() changed. */
         void layOutNotes();

         std::shared_ptr<const NoteClip> mClip;
         mutable std::string mText; // of revision mTextRevision
         mutable uint32_t mTextRevision = 0;

         std::vector<Bar> mBars;
         int mRows = 1;
         uint32_t mBarsRevision = 0;
         double mBarsBeats = 0.0;

         NoteClipTap mLive;
         double mDragFrom = 0.0;
      };

   } // namespace wasm
} // namespace bespoke
