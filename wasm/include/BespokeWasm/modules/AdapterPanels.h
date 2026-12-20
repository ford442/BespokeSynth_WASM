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

      class DrumSeqModule : public Module
      {
      public:
         DrumSeqModule(int id);
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         std::string controlNameAt(float worldX, float worldY) const override;
         bool handleMouseDown(float worldX, float worldY) override;

         bool isStepActive(int track, int step) const;
         void setStepActive(int track, int step, bool active);

      private:
         float gridTop() const;

         int mPatternMask[kDrumSeqTracks] = { 0x1111, 0x1010, 0x4444, 0x0000 };
         int mPitch[kDrumSeqTracks] = { 36, 38, 42, 45 };
         int mSteps = kDrumSeqMaxSteps;
         float mGate = 0.5f;
      };

      class ReverbModule : public Module
      {
      public:
         ReverbModule(int id);
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         std::string controlNameAt(float worldX, float worldY) const override;

      private:
         float mRoomSize = 0.7f;
         float mDamping = 0.3f;
         float mMix = 0.35f;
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
         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;

      private:
         ParamTable mParams;
      };

   } // namespace wasm
} // namespace bespoke
