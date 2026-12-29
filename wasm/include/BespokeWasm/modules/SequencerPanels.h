/**
 * BespokeSynth WASM - Canvas UI of the grid sequencers
 *
 * Each panel draws its grid above the generated sliders. The cells are Mask16 controls with
 * ParamDisplay::Hidden ("row3b" holds steps 17-32 of the fourth row), so the canvas saves,
 * undoes and sends them like any slider.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/ModuleTaps.h"
#include "BespokeWasm/SliderPanelModule.h"

#include <map>
#include <string>

namespace bespoke
{
   namespace wasm
   {
      /** A generated panel that also holds the controls its sliders leave out. */
      class GridPanelModule : public SliderPanelModule
      {
      public:
         GridPanelModule(int id, const WasmModuleAdapter& adapter, float width, float headerHeight);

         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;

      protected:
         int intValue(const std::string& name) const;
         /** The row of cells in the masks `prefix`a, `prefix`b, ... */
         static StepRow maskRow(std::string label, const std::string& prefix, int steps);
         /** Cell `step` of the masks `prefix`a, `prefix`b, ... */
         bool bit(const std::string& prefix, int step) const;
         void setBit(const std::string& prefix, int step, bool on);

         /** Draws the grid; `origin` is the header area's top left on screen. */
         virtual void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) = 0;
         /** A press at (x, y) inside the header area; true when it was used. */
         virtual bool pressHeader(float x, float y)
         {
            (void)x;
            (void)y;
            return false;
         }
         /** The pointer moved while a press the header used is held. */
         virtual void dragHeader(float x, float y)
         {
            (void)x;
            (void)y;
         }

      private:
         std::map<std::string, float> mHidden;
         bool mPainting = false;
      };

      /** Rows of cells, each row dividing the grid's width into its own number of steps. */
      class StepRowsModule : public GridPanelModule
      {
      public:
         StepRowsModule(int id, const WasmModuleAdapter& adapter, const char* prefix, int rows, float rowHeight,
                        float labelWidth, float width);

         std::string controlNameAt(float worldX, float worldY) const override;
         std::vector<StepRow> stepRows() const override;

      protected:
         /** A mask word's cells: its sixteen steps of one row. */
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         virtual int columns(int row) const = 0;
         virtual bool cellShown(int row, int step) const { return bit(mPrefix + std::to_string(row), step); }
         /** A press in the column left of the grid. */
         virtual void pressLabel(int row) { (void)row; }
         virtual void renderLabel(Renderer2D& renderer, int row, float x, float y, float w, float h);

         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;
         bool pressHeader(float x, float y) override;
         void dragHeader(float x, float y) override;

         std::string mPrefix;
         int mRows;
         float mRowHeight;
         float mLabelWidth;

      private:
         /** The cell under (x, y) of the header; false outside the grid. */
         bool cellAt(float x, float y, int& row, int& step) const;

         bool mPaintOn = true;
      };

      class PolyrhythmsModule : public StepRowsModule
      {
      public:
         PolyrhythmsModule(int id, const WasmModuleAdapter& adapter);

      protected:
         int columns(int row) const override;
      };

      /** 16 lanes; the narrow column on the left mutes a lane. */
      class PlaySequencerModule : public StepRowsModule
      {
      public:
         PlaySequencerModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }
         std::string controlNameAt(float worldX, float worldY) const override;
         /** The lanes, and the mutes as a last row with a cell per lane. */
         std::vector<StepRow> stepRows() const override;

      protected:
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         int columns(int row) const override;
         void pressLabel(int row) override;
         void renderLabel(Renderer2D& renderer, int row, float x, float y, float w, float h) override;
      };

      /** Four concentric rings; step 1 is at the top and the rings run clockwise. */
      class CircleSequencerModule : public GridPanelModule
      {
      public:
         CircleSequencerModule(int id, const WasmModuleAdapter& adapter);

         std::string controlNameAt(float worldX, float worldY) const override;
         std::vector<StepRow> stepRows() const override;

      protected:
         /** The square around a ring. */
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;
         bool pressHeader(float x, float y) override;
         void dragHeader(float x, float y) override;

      private:
         bool cellAt(float x, float y, int& ring, int& step) const;
         int ringLength(int ring) const;

         bool mPaintOn = true;
      };

      /** The four Euclidean rings, drawn from their sliders (nothing to click). */
      class EuclideanSequencerModule : public GridPanelModule
      {
      public:
         EuclideanSequencerModule(int id, const WasmModuleAdapter& adapter);

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;
      };

      /** The loop as a piano roll (from the module's tap) and a button that empties it. */
      class NoteLooperModule : public GridPanelModule
      {
      public:
         NoteLooperModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }
         std::string controlNameAt(float worldX, float worldY) const override;

      protected:
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;
         bool pressHeader(float x, float y) override;

      private:
         uint8_t mRoll[kTapDataBytes] = {};
      };

   } // namespace wasm
} // namespace bespoke
