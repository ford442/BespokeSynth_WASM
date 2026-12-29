/**
 * BespokeSynth WASM - Output canvas module
 *
 * The `dcblock` control has no widget: the canvas has never applied a saved value of it, so
 * a switch here would change how existing patches sound.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kMeterHeight = 7.0f;
         constexpr float kMeterGap = 3.0f;
         constexpr float kHeaderHeight = 2.0f * kMeterHeight + kMeterGap + 18.0f;
         constexpr float kMeterDecay = 0.85f; // per UI frame
         constexpr int kClipHold = 60; // UI frames (~1 s)
      }

      OutputModule::OutputModule(int id)
      : SliderPanelModule(id, "output", "Output", ModuleCategory::Other,
                          slidersForType("output", { { "limit", "Limit", SliderFormat::Percent } }), 130.0f, kHeaderHeight)
      {
      }

      void OutputModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float x = (mX + offsetX + kSidePad) * scale;
         const float y = (mY + offsetY + headerTop()) * scale;
         const float w = headerWidth() * scale;
         const float font = UITheme::kSmallFontSize * scale;
         const float labelW = 9.0f * scale;

         // VU: true per-channel peaks before the limiter (values > 1 pin the meter and light CLIP).
         for (int ch = 0; ch < 2; ++ch)
         {
            const float meterY = y + static_cast<float>(ch) * (kMeterHeight + kMeterGap) * scale;
            const float meterX = x + labelW;
            const float meterW = w - labelW;
            drawText(renderer, x, textBaselineCentered(meterY + kMeterHeight * 0.5f * scale, font), ch == 0 ? "L" : "R",
                     UITheme::kTextSecondary, font);
            renderer.fillColor(UITheme::kBgTrack);
            renderer.rect(meterX, meterY, meterW, kMeterHeight * scale);
            renderer.fill();
            const float level = std::max(0.0f, std::min(1.0f, mMeter[ch]));
            renderer.fillColor(level > 0.85f ? UITheme::kAccentAmber : UITheme::kAccentGreen);
            renderer.rect(meterX, meterY, meterW * level, kMeterHeight * scale);
            renderer.fill();
         }

         const bool clipping = mClipHoldFrames > 0;
         const float ledSize = 9.0f * scale;
         const float ledY = y + (2.0f * kMeterHeight + kMeterGap + 9.0f) * scale;
         renderer.fillColor(clipping ? Color(1.0f, 0.2f, 0.1f, 1.0f) : UITheme::kBgElevated);
         WidgetPainter(renderer).drawLED(x, ledY - ledSize * 0.5f, ledSize, ledSize, clipping);
         drawText(renderer, x + ledSize + 4.0f * scale, textBaselineCentered(ledY, font), "CLIP",
                  UITheme::kTextSecondary, font);
         if (mClipHoldFrames > 0)
            --mClipHoldFrames;
      }

      bool OutputModule::wantsLiveFrames(bool transportPlaying) const
      {
         // Playing: the meter follows the engine, which the UI cannot see change. Stopped: it still
         // falls, and the CLIP light still holds, until both are at rest.
         constexpr float kRest = 0.002f;
         return transportPlaying || mMeter[0] > kRest || mMeter[1] > kRest || mClipHoldFrames > 0;
      }

      void OutputModule::setControlValue(const std::string& name, float value)
      {
         if (name == "level")
            mLevel = std::max(0.0f, std::min(1.0f, value));
         else if (name == "meterL" || name == "meterR")
         {
            const int ch = name == "meterL" ? 0 : 1;
            mMeter[ch] = std::max(value, mMeter[ch] * kMeterDecay);
            if (value > 1.0f)
               mClipHoldFrames = kClipHold;
         }
         else
            SliderPanelModule::setControlValue(name, value);
      }

      float OutputModule::getControlValue(const std::string& name) const
      {
         if (name == "level")
            return mLevel;
         if (name == "meterL")
            return mMeter[0];
         if (name == "meterR")
            return mMeter[1];
         return SliderPanelModule::getControlValue(name);
      }

   } // namespace wasm
} // namespace bespoke
