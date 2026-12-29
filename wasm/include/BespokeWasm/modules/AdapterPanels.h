/**
 * BespokeSynth WASM - Canvas UI of adapters whose panel is more than generated sliders
 *
 * UI module only: the adapters (DSP) do not know these classes exist. ModuleFactory maps
 * each type id to its UI (UiModuleFactories.cpp).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Module.h"
#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/adapters/DrumSeqModuleAdapter.h"
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      /** The four tracks' step grids over steps, gate and the tracks' pitches. */
      class DrumSeqModule : public SliderPanelModule
      {
      public:
         explicit DrumSeqModule(int id);
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;
         std::vector<StepRow> stepRows() const override;

         bool isStepActive(int track, int step) const;
         void setStepActive(int track, int step, bool active);

      protected:
         bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** The grid's cell (track, step), in the module's own coordinates. */
         void cellRect(int track, int step, float& x, float& y, float& size) const;
         /** The track and step under a world point; false off the grid (step -1 on a track's label). */
         bool hitGrid(float worldX, float worldY, int& track, int& step) const;

         int mPatternMask[kDrumSeqTracks] = { 0x1111, 0x1010, 0x4444, 0x0000 };
      };

      class ReverbModule : public SliderPanelModule
      {
      public:
         explicit ReverbModule(int id);
      };

      /** Slider panel plus a capture status line and a live level bar. */
      class InputModule : public SliderPanelModule
      {
      public:
         InputModule(int id, std::vector<SliderSpec> specs);
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         bool wantsLiveFrames(bool transportPlaying) const override;

      private:
         float mLevel = 0.0f;
      };

      /** Sliders plus the live response curve of the current settings. */
      class EqModule : public SliderPanelModule
      {
      public:
         static constexpr float kCurveHeight = 56.0f;
         static constexpr int kPoints = 96;
         static constexpr float kRangeDb = 18.0f;
         // The canvas has no device rate; 48 kHz only moves the curve near Nyquist.
         static constexpr float kDisplayRate = 48000.0f;

         EqModule(int id, std::vector<SliderSpec> specs, ParamTable params);

         /** Each band has a point on the response curve: across is its frequency, up its gain. */
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;
         std::string controlNameAt(float worldX, float worldY) const override;
         /** World position of a band's point, as drawn. */
         void bandPoint(int band, float& x, float& y) const;
         /** World rect of the response curve. */
         void curveRect(float& x, float& y, float& w, float& h) const;

      protected:
         void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         /** The band whose point is under the pointer, or -1. */
         int bandAt(float worldX, float worldY) const;

         ParamTable mParams;
         int mDragBand = -1;
         float mGrabX = 0.0f, mGrabY = 0.0f; // point minus pointer at the press
      };

   } // namespace wasm
} // namespace bespoke
