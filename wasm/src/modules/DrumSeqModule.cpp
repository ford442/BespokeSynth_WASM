/**
 * BespokeSynth WASM - Drum sequencer canvas UI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cctype>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kCell = 9.0f;
         constexpr float kGap = 2.0f;
         constexpr float kLabelW = 28.0f;
         constexpr float kGridWidth = kLabelW + kDrumSeqMaxSteps * (kCell + kGap);
         constexpr float kWidth = kGridWidth + 2.0f * SliderPanelModule::kSidePad;
         constexpr float kGridHeight = kDrumSeqTracks * (kCell + kGap) - kGap;
         constexpr float kHeaderHeight = kGridHeight + 6.0f;

         const char* const kTrackNames[kDrumSeqTracks] = { "kick", "snare", "hat", "tom" };
         const char* const kTrackPitchNames[kDrumSeqTracks] = { "kickpitch", "snarepitch", "hatpitch", "tompitch" };
         const char* const kTrackLabels[kDrumSeqTracks] = { "Kick", "Snr", "Hat", "Tom" };
      }

      DrumSeqModule::DrumSeqModule(int id)
      : SliderPanelModule(id, "drumseq", "Drum Sequencer", ModuleCategory::Pulse,
                          slidersForType("drumseq",
                                         {
                                         { "steps", "Steps", SliderFormat::Integer },
                                         { "gate", "Gate", SliderFormat::Percent },
                                         { "kickpitch", "Kick note", SliderFormat::Integer },
                                         { "snarepitch", "Snare note", SliderFormat::Integer },
                                         { "hatpitch", "Hat note", SliderFormat::Integer },
                                         { "tompitch", "Tom note", SliderFormat::Integer },
                                         }),
                          kWidth, kHeaderHeight)
      {
      }

      std::vector<Module::StepRow> DrumSeqModule::stepRows() const
      {
         std::vector<StepRow> rows;
         for (const char* const track : kTrackNames)
         {
            rows.push_back({ track, static_cast<int>(getControlValue("steps")), { track } });
            rows.back().label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(track[0])));
         }
         return rows;
      }

      bool DrumSeqModule::isStepActive(int track, int step) const
      {
         if (track < 0 || track >= kDrumSeqTracks || step < 0 || step >= kDrumSeqMaxSteps)
            return false;
         return (mPatternMask[track] & (1 << step)) != 0;
      }

      void DrumSeqModule::setStepActive(int track, int step, bool active)
      {
         if (track < 0 || track >= kDrumSeqTracks || step < 0 || step >= kDrumSeqMaxSteps)
            return;
         if (active)
            mPatternMask[track] |= (1 << step);
         else
            mPatternMask[track] &= ~(1 << step);
      }

      void DrumSeqModule::cellRect(int track, int step, float& x, float& y, float& size) const
      {
         x = kSidePad + kLabelW + static_cast<float>(step) * (kCell + kGap);
         y = headerTop() + static_cast<float>(track) * (kCell + kGap);
         size = kCell;
      }

      bool DrumSeqModule::hitGrid(float worldX, float worldY, int& track, int& step) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x < 0.0f || x >= kGridWidth || y < 0.0f || y >= kGridHeight)
            return false;
         track = std::min(kDrumSeqTracks - 1, static_cast<int>(y / (kCell + kGap)));
         step = x < kLabelW ? -1 : std::min(kDrumSeqMaxSteps - 1, static_cast<int>((x - kLabelW) / (kCell + kGap)));
         return true;
      }

      void DrumSeqModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float font = UITheme::kValueFontSize * scale;
         const int steps = static_cast<int>(getControlValue("steps"));
         for (int track = 0; track < kDrumSeqTracks; ++track)
         {
            float x = 0.0f, y = 0.0f, size = 0.0f;
            cellRect(track, 0, x, y, size);
            drawText(renderer, (mX + offsetX + kSidePad) * scale,
                     textBaselineCentered((mY + offsetY + y + size * 0.5f) * scale, font), kTrackLabels[track],
                     UITheme::kTextSecondary, font);
            for (int step = 0; step < kDrumSeqMaxSteps; ++step)
            {
               cellRect(track, step, x, y, size);
               if (step >= steps)
                  renderer.fillColor(UITheme::kBgElevated);
               else if (isStepActive(track, step))
                  renderer.fillColor(UITheme::kSliderFill);
               else
                  renderer.fillColor((step % 4) == 0 ? UITheme::kKnobBg : UITheme::kBgTrack);
               renderer.roundedRect((mX + offsetX + x) * scale, (mY + offsetY + y) * scale, size * scale, size * scale,
                                    2.0f * scale);
               renderer.fill();
            }
         }
      }

      bool DrumSeqModule::handleMouseDown(float worldX, float worldY)
      {
         int track = 0;
         int step = -1;
         if (!hitGrid(worldX, worldY, track, step))
            return SliderPanelModule::handleMouseDown(worldX, worldY);
         if (step < 0 || step >= static_cast<int>(getControlValue("steps")))
            return false;
         setStepActive(track, step, !isStepActive(track, step));
         return true;
      }

      bool DrumSeqModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         for (int track = 0; track < kDrumSeqTracks; ++track)
         {
            if (name != kTrackNames[track])
               continue;
            float size = 0.0f;
            cellRect(track, 0, x, y, size);
            w = kGridWidth - kLabelW;
            h = size;
            return true;
         }
         return false;
      }

      std::string DrumSeqModule::controlNameAt(float worldX, float worldY) const
      {
         // A track's label names its pitch; its cells name its pattern.
         int track = 0;
         int step = -1;
         if (!hitGrid(worldX, worldY, track, step))
            return SliderPanelModule::controlNameAt(worldX, worldY);
         return step < 0 ? kTrackPitchNames[track] : kTrackNames[track];
      }

      void DrumSeqModule::setControlValue(const std::string& name, float value)
      {
         for (int track = 0; track < kDrumSeqTracks; ++track)
         {
            if (name == kTrackNames[track])
            {
               mPatternMask[track] = static_cast<int>(value) & 0xFFFF;
               return;
            }
         }
         SliderPanelModule::setControlValue(name, value);
      }

      float DrumSeqModule::getControlValue(const std::string& name) const
      {
         for (int track = 0; track < kDrumSeqTracks; ++track)
         {
            if (name == kTrackNames[track])
               return static_cast<float>(mPatternMask[track]);
         }
         return SliderPanelModule::getControlValue(name);
      }

      bool DrumSeqModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         for (int track = 0; track < kDrumSeqTracks; ++track)
         {
            if (name == kTrackNames[track])
            {
               minValue = 0.0f;
               maxValue = 65535.0f;
               return true;
            }
         }
         return SliderPanelModule::controlRange(name, minValue, maxValue);
      }

   } // namespace wasm
} // namespace bespoke
