/**
 * BespokeSynth WASM - Step sequencer canvas UI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr int kColumns = 8;
         constexpr float kGap = 2.0f;
         constexpr float kWidth = 170.0f;
         constexpr float kCell = (kWidth - 2.0f * SliderPanelModule::kSidePad - (kColumns - 1) * kGap) / kColumns;
         constexpr float kGridHeight = 2.0f * kCell + kGap;
         constexpr float kHeaderHeight = kGridHeight + 4.0f;
      }

      StepSequencerModule::StepSequencerModule(int id)
      : SliderPanelModule(id, "stepsequencer", "Step Sequencer", ModuleCategory::Pulse,
                          slidersForType("stepsequencer",
                                         {
                                         { "steps", "Steps", SliderFormat::Integer },
                                         { "pitch", "Pitch", SliderFormat::Integer },
                                         { "gate", "Gate", SliderFormat::Percent },
                                         }),
                          kWidth, kHeaderHeight)
      {
      }

      bool StepSequencerModule::isStepActive(int step) const
      {
         if (step < 0 || step >= kStepCount)
            return false;
         return (mPatternMask & (1 << step)) != 0;
      }

      void StepSequencerModule::setStepActive(int step, bool active)
      {
         if (step < 0 || step >= kStepCount)
            return;
         if (active)
            mPatternMask |= (1 << step);
         else
            mPatternMask &= ~(1 << step);
      }

      void StepSequencerModule::stepRect(int step, float& x, float& y, float& size) const
      {
         x = kSidePad + static_cast<float>(step % kColumns) * (kCell + kGap);
         y = headerTop() + static_cast<float>(step / kColumns) * (kCell + kGap);
         size = kCell;
      }

      void StepSequencerModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const int steps = static_cast<int>(getControlValue("steps"));
         const auto draw = [&](int step, float grow)
         {
            float x = 0.0f, y = 0.0f, size = 0.0f;
            stepRect(step, x, y, size);
            renderer.roundedRect((mX + offsetX + x - grow) * scale, (mY + offsetY + y - grow) * scale,
                                 (size + 2.0f * grow) * scale, (size + 2.0f * grow) * scale, (2.0f + grow) * scale);
         };
         for (int i = 0; i < steps; ++i)
         {
            renderer.fillColor(isStepActive(i) ? UITheme::kSliderFill
                                               : ((i % 4) == 0 ? UITheme::kKnobBg : UITheme::kBgTrack));
            draw(i, 0.0f);
            renderer.fill();
         }
         // While it plays: the step that sounds now.
         if (mLivePhase >= 0.0f && steps > 0)
         {
            renderer.strokeColor(UITheme::kTextPrimary);
            renderer.strokeWidth(std::max(1.0f, 1.5f * scale));
            draw(std::min(steps - 1, static_cast<int>(mLivePhase * static_cast<float>(steps))), 1.0f);
            renderer.stroke();
         }
      }

      bool StepSequencerModule::handleMouseDown(float worldX, float worldY)
      {
         const int steps = static_cast<int>(getControlValue("steps"));
         for (int i = 0; i < steps; ++i)
         {
            float x = 0.0f, y = 0.0f, size = 0.0f;
            stepRect(i, x, y, size);
            if (worldX >= mX + x && worldX <= mX + x + size && worldY >= mY + y && worldY <= mY + y + size)
            {
               setStepActive(i, !isStepActive(i));
               return true;
            }
         }
         return SliderPanelModule::handleMouseDown(worldX, worldY);
      }

      bool StepSequencerModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         if (name != "pattern")
            return false;
         x = kSidePad;
         y = headerTop();
         w = headerWidth();
         h = kGridHeight;
         return true;
      }

      std::string StepSequencerModule::controlNameAt(float worldX, float worldY) const
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         headerControlRect("pattern", x, y, w, h);
         if (worldX >= mX + x && worldX <= mX + x + w && worldY >= mY + y && worldY <= mY + y + h)
            return "pattern";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      void StepSequencerModule::setControlValue(const std::string& name, float value)
      {
         if (name == "pattern")
            mPatternMask = static_cast<int>(value) & 0xFFFF;
         else
            SliderPanelModule::setControlValue(name, value);
      }

      float StepSequencerModule::getControlValue(const std::string& name) const
      {
         if (name == "pattern")
            return static_cast<float>(mPatternMask);
         return SliderPanelModule::getControlValue(name);
      }

      bool StepSequencerModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         if (name != "pattern")
            return SliderPanelModule::controlRange(name, minValue, maxValue);
         minValue = 0.0f;
         maxValue = 65535.0f;
         return true;
      }

   } // namespace wasm
} // namespace bespoke
