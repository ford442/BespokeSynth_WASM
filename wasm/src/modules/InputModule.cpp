/**
 * BespokeSynth WASM - Input (microphone) canvas UI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/InputAudioBus.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kStatusHeight = 24.0f;
         constexpr float kMeterHeight = 6.0f;
      }

      InputModule::InputModule(int id, std::vector<SliderSpec> specs)
      : SliderPanelModule(id, "input", "Input", ModuleCategory::Synth, std::move(specs), 150.0f)
      {
         setSize(mWidth, mHeight + kStatusHeight);
      }

      bool InputModule::wantsLiveFrames(bool /*transportPlaying*/) const
      {
         // The level bar follows the microphone whether or not the transport runs, and falls afterwards.
         return InputAudioBus::instance().captureActive() || mLevel > 0.002f;
      }

      void InputModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         SliderPanelModule::render(renderer, offsetX, offsetY, scale);

         auto& bus = InputAudioBus::instance();
         // Fast attack, slow release, so a short syllable is still visible for a few frames.
         mLevel = std::max(bus.takePeak(), mLevel * 0.9f);

         const float screenX = (mX + offsetX) * scale;
         const float screenY = (mY + offsetY) * scale;
         const float font = UITheme::kValueFontSize * scale;
         const float top = screenY + (mHeight - kStatusHeight) * scale;
         const float barX = screenX + kSidePad * scale;
         const float barW = (mWidth - 2.0f * kSidePad) * scale;

         if (!bus.captureActive())
         {
            drawText(renderer, barX, textBaselineFromTop(renderer, top + 4.0f * scale),
                     "Mic off - press Input", UITheme::kTextSecondary, font);
            return;
         }
         const float level = std::max(0.0f, std::min(1.0f, mLevel));
         WidgetPainter(renderer).drawSlider(barX, top + 8.0f * scale, barW, kMeterHeight * scale, level,
                                            Color(0.2f, 0.2f, 0.22f, 1.0f),
                                            level > 0.9f ? Color(0.9f, 0.3f, 0.25f, 0.9f) : Color(0.35f, 0.75f, 0.45f, 0.9f));
      }

   } // namespace wasm
} // namespace bespoke
