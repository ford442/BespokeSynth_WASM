/**
 * BespokeSynth WASM - Reverb canvas UI
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      ReverbModule::ReverbModule(int id)
      : Module(id, "reverb", "Reverb", ModuleCategory::AudioEffect)
      {
         setSize(140, 100);
      }

      void ReverbModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         float screenX = (mX + offsetX) * scale;
         float screenY = (mY + offsetY) * scale;
         const float contentTop = screenY + (kTitleBarHeight + 18) * scale;
         const float valueFont = UITheme::kValueFontSize * scale;
         const float lineH = textLineSpacing(valueFont, scale);
         const float textX = screenX + 10 * scale;

         char roomText[32];
         snprintf(roomText, sizeof(roomText), "Room %.0f%%", mRoomSize * 100.0f);
         drawText(renderer, textX, textBaselineForLine(contentTop, 0, valueFont, scale),
                  roomText, UITheme::kTextValue, valueFont);

         char dampText[32];
         snprintf(dampText, sizeof(dampText), "Damp %.0f%%", mDamping * 100.0f);
         drawText(renderer, textX, textBaselineForLine(contentTop, 1, valueFont, scale),
                  dampText, UITheme::kTextSecondary, valueFont);

         char mixText[32];
         snprintf(mixText, sizeof(mixText), "Mix %.0f%%", mMix * 100.0f);
         drawText(renderer, textX, textBaselineForLine(contentTop, 2, valueFont, scale),
                  mixText, UITheme::kTextSecondary, valueFont);

         (void)lineH;
      }

      std::string ReverbModule::controlNameAt(float worldX, float worldY) const
      {
         return textLineControlAt(worldX, worldY, kTitleBarHeight + 18.0f, UITheme::kValueFontSize,
                                  { "room", "damping", "mix" });
      }

      void ReverbModule::setControlValue(const std::string& name, float value)
      {
         if (name == "room")
            mRoomSize = value;
         else if (name == "damping")
            mDamping = value;
         else if (name == "mix")
            mMix = value;
      }

      float ReverbModule::getControlValue(const std::string& name) const
      {
         if (name == "room")
            return mRoomSize;
         if (name == "damping")
            return mDamping;
         if (name == "mix")
            return mMix;
         return 0.0f;
      }

   } // namespace wasm
} // namespace bespoke
