/**
 * BespokeSynth WASM
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmParams.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kCurveMinHz = 20.0f;
         constexpr float kCurveMaxHz = 20000.0f;
         constexpr float kCurveFloorDb = -30.0f;
         constexpr float kCurveCeilingDb = 20.0f;
         /** The point keeps this share of the box clear at the top and bottom, so it is never half outside. */
         constexpr float kPointFloor = 0.15f;
         constexpr float kPointGrabRadius = 7.0f;
      }

      FilterModule::FilterModule(int id)
      : Module(id, "filter", "Filter", ModuleCategory::AudioEffect)
      {
         setSize(150, 128);
      }

      float FilterModule::contentOffset() const
      {
         // Below the port rows, so the type line does not sit on the CV input's label.
         const size_t rows = std::max<size_t>(std::max(mInputs.size(), mOutputs.size()), 1);
         return kTitleBarHeight + kPortTopOffset + kPortSpacing * static_cast<float>(rows - 1) + 8.0f;
      }

      void FilterModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         float screenX = (mX + offsetX) * scale;
         float screenY = (mY + offsetY) * scale;

         const float contentTop = screenY + contentOffset() * scale;
         const float valueFont = UITheme::kValueFontSize * scale;
         const float labelFont = UITheme::kLabelFontSize * scale;
         const float lineFont = std::max(valueFont, labelFont);
         const float lineH = textLineSpacing(lineFont, scale);
         const float textX = screenX + 10 * scale;

         const char* typeNames[] = { "Low-pass", "High-pass", "Band-pass" };
         drawText(renderer, textX, textBaselineForLine(contentTop, 0, lineFont, scale),
                  typeNames[mType % 3], UITheme::kTextPrimary, labelFont);

         char cutText[48];
         snprintf(cutText, sizeof(cutText), "Cutoff ");
         formatFrequency(mCutoff, cutText + 7, sizeof(cutText) - 7);
         drawText(renderer, textX, textBaselineForLine(contentTop, 1, lineFont, scale),
                  cutText, UITheme::kTextValue, valueFont);

         char resText[32];
         snprintf(resText, sizeof(resText), "Resonance %.2f", mResonance);
         drawText(renderer, textX, textBaselineForLine(contentTop, 2, lineFont, scale),
                  resText, UITheme::kTextSecondary, valueFont);

         // The response over 20 Hz .. 20 kHz, with the point that sets cutoff (across) and resonance (up).
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float curveX = (cx + offsetX) * scale;
         const float curveY = (cy + offsetY) * scale;
         const float curveW = cw * scale;
         const float curveH = ch * scale;
         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(curveX, curveY, curveW, curveH, 2.0f * scale);
         renderer.fill();
         const auto yOf = [&](float db)
         {
            return curveY + curveH * (1.0f - std::clamp((db - kCurveFloorDb) / (kCurveCeilingDb - kCurveFloorDb), 0.0f, 1.0f));
         };
         renderer.strokeColor(UITheme::kSliderFill);
         renderer.strokeWidth(1.5f * scale);
         constexpr int kPieces = 32;
         float previous = yOf(responseDb(kCurveMinHz));
         for (int i = 1; i <= kPieces; ++i)
         {
            const float t = static_cast<float>(i) / kPieces;
            const float y = yOf(responseDb(kCurveMinHz * std::pow(kCurveMaxHz / kCurveMinHz, t)));
            renderer.line(curveX + (t - 1.0f / kPieces) * curveW, previous, curveX + t * curveW, y);
            previous = y;
         }
         float px = 0.0f, py = 0.0f;
         curvePoint(px, py);
         const float handle = std::max(2.0f, 3.5f * scale);
         renderer.fillColor(mDraggingCurve ? UITheme::kTextPrimary : UITheme::kSliderFill);
         renderer.circle((px + offsetX) * scale, (py + offsetY) * scale, handle);
         renderer.fill();
         renderer.strokeColor(UITheme::kTextPrimary);
         renderer.strokeWidth(1.0f);
         renderer.circle((px + offsetX) * scale, (py + offsetY) * scale, handle);
         renderer.stroke();
      }

      void FilterModule::curveRect(float& x, float& y, float& w, float& h) const
      {
         const float lineFont = std::max(UITheme::kValueFontSize, UITheme::kLabelFontSize);
         x = mX + 10.0f;
         y = mY + contentOffset() + textLineSpacing(lineFont, 1.0f) * 3.0f;
         w = mWidth - 20.0f;
         h = std::max(8.0f, mY + mHeight - 6.0f - y);
      }

      float FilterModule::responseDb(float hz) const
      {
         // A two-pole section: flat in the pass band, 12 dB an octave past the cutoff, a peak of Q at it.
         const float r = hz / std::max(1.0f, mCutoff);
         const float q = 0.6f + std::clamp(mResonance, 0.0f, 1.0f) * 7.4f;
         const float denominator = std::sqrt((1.0f - r * r) * (1.0f - r * r) + (r / q) * (r / q));
         const float numerator = mType == 1 ? r * r : (mType == 2 ? r / q : 1.0f);
         return 20.0f * std::log10(std::max(1.0e-6f, numerator / std::max(1.0e-6f, denominator)));
      }

      void FilterModule::curvePoint(float& x, float& y) const
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float t = std::log(std::clamp(mCutoff, kCurveMinHz, kCurveMaxHz) / kCurveMinHz) / std::log(kCurveMaxHz / kCurveMinHz);
         x = cx + t * cw;
         // Up the box by the resonance itself, so the whole range is reachable whatever the type.
         y = cy + ch * (1.0f - (kPointFloor + (1.0f - 2.0f * kPointFloor) * std::clamp(mResonance, 0.0f, 1.0f)));
      }

      void FilterModule::setFromCurve(float worldX, float worldY)
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float across = std::clamp((worldX - cx) / cw, 0.0f, 1.0f);
         const float up = std::clamp(1.0f - (worldY - cy) / ch, 0.0f, 1.0f);
         mCutoff = kCurveMinHz * std::pow(kCurveMaxHz / kCurveMinHz, across);
         mResonance = std::clamp((up - kPointFloor) / (1.0f - 2.0f * kPointFloor), 0.0f, 1.0f);
      }

      bool FilterModule::handleMouseDown(float worldX, float worldY)
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         if (worldX < cx || worldX > cx + cw || worldY < cy || worldY > cy + ch)
            return false;
         // Only the point is grabbed: a press elsewhere on the curve is still the cutoff control
         // (its drag, MIDI learn and modulation target), as before.
         float px = 0.0f, py = 0.0f;
         curvePoint(px, py);
         if (std::hypot(worldX - px, worldY - py) > kPointGrabRadius)
            return false;
         mDraggingCurve = true;
         return true;
      }

      bool FilterModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         (void)dx;
         (void)dy;
         if (!mDraggingCurve)
            return false;
         setFromCurve(worldX, worldY);
         return true;
      }

      void FilterModule::handleMouseUp()
      {
         mDraggingCurve = false;
      }

      std::string FilterModule::controlNameAt(float worldX, float worldY) const
      {
         // Mirrors render(): type, cutoff, resonance text lines under the ports.
         const float lineFont = std::max(UITheme::kValueFontSize, UITheme::kLabelFontSize);
         const float lineH = textLineSpacing(lineFont, 1.0f);
         const float localY = worldY - mY - contentOffset();
         if (worldX < mX || worldX > mX + mWidth || localY < 0.0f)
            return {};
         const int line = static_cast<int>(localY / lineH);
         if (line == 0)
            return "type";
         // Line 1 and the response curve below the text both mean cutoff.
         return line == 2 ? "resonance" : "cutoff";
      }

      void FilterModule::setControlValue(const std::string& name, float value)
      {
         if (name == "cutoff")
            mCutoff = value;
         else if (name == "resonance")
            mResonance = value;
         else if (name == "type")
            mType = choiceIndex(value, 3);
      }

      float FilterModule::getControlValue(const std::string& name) const
      {
         if (name == "cutoff")
            return mCutoff;
         if (name == "resonance")
            return mResonance;
         if (name == "type")
            return static_cast<float>(mType);
         return 0.0f;
      }

   }
}
