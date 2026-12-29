/**
 * BespokeSynth WASM - Looper canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kButtonHeight = 22.0f;
         constexpr float kButtonGap = 4.0f;
         constexpr float kHeaderHeight = kButtonHeight + 4.0f;
         constexpr const char* kButtonLabels[3] = { "Rec", "Dub", "Play" };
      }

      LooperModule::LooperModule(int id)
      : SliderPanelModule(id, "looper", "Looper", ModuleCategory::AudioEffect,
                          slidersForType("looper",
                                         {
                                         { "bars", "Bars", SliderFormat::Integer },
                                         { "mix", "Mix", SliderFormat::Percent },
                                         }),
                          170.0f, kHeaderHeight)
      {
      }

      void LooperModule::buttonRect(int button, float& x, float& y, float& w, float& h) const
      {
         w = (headerWidth() - 2.0f * kButtonGap) / 3.0f;
         h = kButtonHeight;
         x = kSidePad + static_cast<float>(button) * (w + kButtonGap);
         y = headerTop();
      }

      void LooperModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float font = UITheme::kLabelFontSize * scale;
         const Color fills[3] = { UITheme::kAccentMagenta, UITheme::kAccentAmber, UITheme::kAccentGreen };
         for (int button = 0; button < 3; ++button)
         {
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            buttonRect(button, x, y, w, h);
            const bool active = mCommand == button + 1;
            const Color& fill = active ? fills[button] : UITheme::kBgTrack;
            renderer.fillColor(fill);
            renderer.roundedRect((mX + offsetX + x) * scale, (mY + offsetY + y) * scale, w * scale, h * scale, 3.0f * scale);
            renderer.fill();
            renderer.fontSize(font);
            const float labelW = renderer.textWidth(kButtonLabels[button]);
            drawText(renderer, (mX + offsetX + x + w * 0.5f) * scale - labelW * 0.5f,
                     textBaselineCentered((mY + offsetY + y + h * 0.5f) * scale, font), kButtonLabels[button],
                     active ? textOnFill(fill) : UITheme::kTextPrimary, font);
         }
      }

      bool LooperModule::handleMouseDown(float worldX, float worldY)
      {
         for (int button = 0; button < 3; ++button)
         {
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            buttonRect(button, x, y, w, h);
            if (worldX < mX + x || worldX > mX + x + w || worldY < mY + y || worldY > mY + y + h)
               continue;
            // Rec again keeps the take and plays it (4 stops); Dub and Play toggle with each other.
            if (button == 0)
               mCommand = mCommand == 1 ? 4 : 1;
            else if (button == 1)
               mCommand = mCommand == 2 ? 3 : 2;
            else
               mCommand = mCommand == 3 ? 4 : 3;
            return true;
         }
         return SliderPanelModule::handleMouseDown(worldX, worldY);
      }

      bool LooperModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         if (name != "command")
            return false;
         x = kSidePad;
         y = headerTop();
         w = headerWidth();
         h = kButtonHeight;
         return true;
      }

      std::string LooperModule::controlNameAt(float worldX, float worldY) const
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         headerControlRect("command", x, y, w, h);
         if (worldX >= mX + x && worldX <= mX + x + w && worldY >= mY + y && worldY <= mY + y + h)
            return "command";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      void LooperModule::setControlValue(const std::string& name, float value)
      {
         if (name == "command")
            mCommand = static_cast<int>(value);
         else
            SliderPanelModule::setControlValue(name, value);
      }

      float LooperModule::getControlValue(const std::string& name) const
      {
         if (name == "command")
            return static_cast<float>(mCommand);
         return SliderPanelModule::getControlValue(name);
      }

      bool LooperModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         if (name != "command")
            return SliderPanelModule::controlRange(name, minValue, maxValue);
         minValue = 0.0f;
         maxValue = 4.0f;
         return true;
      }

   } // namespace wasm
} // namespace bespoke
