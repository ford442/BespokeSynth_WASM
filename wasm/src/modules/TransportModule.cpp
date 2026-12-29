/**
 * BespokeSynth WASM - Transport canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kButtonWidth = 24.0f;
         constexpr float kButtonHeight = 20.0f;
         constexpr float kHeaderHeight = kButtonHeight + 4.0f;
      }

      TransportModule::TransportModule(int id)
      : SliderPanelModule(id, "transport", "Transport", ModuleCategory::Other,
                          slidersForType("transport",
                                         {
                                         { "bpm", "Tempo (BPM)", SliderFormat::Bpm },
                                         { "swing", "Swing", SliderFormat::Percent },
                                         }),
                          170.0f, kHeaderHeight)
      {
      }

      void TransportModule::playButtonRect(float& x, float& y, float& w, float& h) const
      {
         x = kSidePad;
         y = headerTop();
         w = kButtonWidth;
         h = kButtonHeight;
      }

      bool TransportModule::playButtonAt(float worldX, float worldY) const
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         playButtonRect(x, y, w, h);
         return worldX >= mX + x && worldX <= mX + x + w && worldY >= mY + y && worldY <= mY + y + h;
      }

      void TransportModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         playButtonRect(x, y, w, h);
         const float bx = (mX + offsetX + x) * scale;
         const float by = (mY + offsetY + y) * scale;
         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(bx, by, w * scale, h * scale, 3.0f * scale);
         renderer.fill();

         const float iconX = bx + 7.0f * scale;
         const float iconY = by + 4.0f * scale;
         const float iconH = (h - 8.0f) * scale;
         renderer.fillColor(mPlaying ? UITheme::kAccentGreen : UITheme::kTextSecondary);
         if (mPlaying)
         {
            renderer.rect(iconX, iconY, 3.5f * scale, iconH);
            renderer.fill();
            renderer.rect(iconX + 6.5f * scale, iconY, 3.5f * scale, iconH);
            renderer.fill();
         }
         else
         {
            renderer.beginPath();
            renderer.moveTo(iconX, iconY);
            renderer.lineTo(iconX + 11.0f * scale, iconY + iconH * 0.5f);
            renderer.lineTo(iconX, iconY + iconH);
            renderer.closePath();
            renderer.fill();
         }

         const float font = UITheme::kValueFontSize * scale;
         const float textX = bx + (w + 8.0f) * scale;
         char timeSignature[16];
         snprintf(timeSignature, sizeof(timeSignature), "%d/%d", mTimeSigTop, mTimeSigBottom);
         drawText(renderer, textX, textBaselineCentered(by + 6.0f * scale, font),
                  mPlaying ? "Playing" : "Stopped", mPlaying ? UITheme::kAccentGreen : UITheme::kTextSecondary, font);
         drawText(renderer, textX, textBaselineCentered(by + 16.0f * scale, font), "Space: play/stop",
                  UITheme::kTextSecondary, font);
         renderer.fontSize(font);
         drawText(renderer, (mX + offsetX + mWidth - kSidePad) * scale - renderer.textWidth(timeSignature),
                  textBaselineCentered(by + 6.0f * scale, font), timeSignature, UITheme::kTextSecondary, font);
      }

      void TransportModule::setBPM(float bpm)
      {
         SliderPanelModule::setControlValue("bpm", bpm);
      }

      void TransportModule::setControlValue(const std::string& name, float value)
      {
         if (name == "playing")
            mPlaying = value > 0.5f;
         else if (name == "timesig_top")
            mTimeSigTop = static_cast<int>(value);
         else if (name == "timesig_bottom")
            mTimeSigBottom = static_cast<int>(value);
         else
            SliderPanelModule::setControlValue(name, value);
      }

      float TransportModule::getControlValue(const std::string& name) const
      {
         if (name == "playing")
            return mPlaying ? 1.0f : 0.0f;
         return SliderPanelModule::getControlValue(name);
      }

   } // namespace wasm
} // namespace bespoke
