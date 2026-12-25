/**
 * BespokeSynth WASM - Canvas UI of the visualizers
 *
 * Each panel keeps a copy of what its module's tap held (absorbTap, once a host frame) and
 * draws it above the generated sliders. A stopped transport hands them an empty tap, so
 * they go quiet.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/modules/SequencerPanels.h"

#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      /** A stereo level bar per channel, with a held peak and a clip lamp. */
      class AudioMeterModule : public GridPanelModule
      {
      public:
         AudioMeterModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         /** Also while a held peak is still falling. */
         bool wantsLiveFrames(bool transportPlaying) const override;

         /** 0 .. 1 on the meter. */
         float level(int channel) const { return mLevel[channel & 1]; }
         bool clipped() const { return mClipFrames > 0; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         float mLevel[2]{};
         float mHold[2]{};
         int mClipFrames = 0;
      };

      /** A scope that starts each frame at a rising zero crossing. */
      class WaveformViewerModule : public GridPanelModule
      {
      public:
         WaveformViewerModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

         /** What is drawn: AudioAnalysis::kFftSize points. */
         const float* window() const { return mWindow; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         float mWindow[AudioAnalysis::kFftSize]{};
      };

      class SpectralDisplayModule : public GridPanelModule
      {
      public:
         SpectralDisplayModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         float mWindow[AudioAnalysis::kFftSize]{};
      };

      class LissajousModule : public GridPanelModule
      {
      public:
         LissajousModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         static constexpr int kPoints = 1024;
         static constexpr int kDelay = 90; // the autocorrelation lag, in frames

         float mLeft[kPoints + kDelay]{};
         float mRight[kPoints + kDelay]{};
         bool mSounding = false;
      };

      class KeyboardDisplayModule : public GridPanelModule
      {
      public:
         KeyboardDisplayModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

         bool lit(int pitch) const { return pitch >= 0 && pitch < 128 && mHeld[pitch] != 0; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         uint8_t mHeld[128]{};
      };

      class ChordDisplayerModule : public GridPanelModule
      {
      public:
         ChordDisplayerModule(int id, const WasmModuleAdapter& adapter);

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }

         /** Empty while nothing is held. */
         const std::string& chord() const { return mChord; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         std::vector<uint8_t> mSeen; // the tap bytes mChord was named from
         std::string mChord;
      };

   } // namespace wasm
} // namespace bespoke
