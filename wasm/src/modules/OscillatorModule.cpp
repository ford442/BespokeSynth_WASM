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
#include "BespokeWasm/dsp/BlepOscillator.h"
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         // Content starts below the two input-port rows (Pitch, Mod) so port labels never overlap it.
         constexpr float kContentTop = 38.0f;
         constexpr float kRightColumn = 90.0f;
      }

      OscillatorModule::OscillatorModule(int id)
      : Module(id, "oscillator", "Oscillator", ModuleCategory::Synth)
      {
         setSize(160, 136);
         // Right of the waveform preview, which takes the left half of the last rows.
         const float top = kTitleBarHeight + kContentTop + 37.0f;
         mExpression.place(ExpressionControls::Pressure, kRightColumn, top);
         mExpression.place(ExpressionControls::Slide, kRightColumn, top + ExpressionControls::kCellHeight + 4.0f);
         const float rows = kTitleBarHeight + kContentTop;
         mCells.add("unison", "Unison", kRightColumn, rows, 60.0f);
         mCells.add("detune", "Detune", kRightColumn, rows + PanelCells::kCellHeight, 60.0f);
         mCells.add("spread", "Spread", kRightColumn, rows + 2.0f * PanelCells::kCellHeight, 60.0f);
         mCells.add("pulseWidth", "Width", 10.0f, 124.0f, 70.0f); // under the waveform preview
         updateCells();
      }

      void OscillatorModule::updateCells()
      {
         float unison = 1.0f;
         mCells.get("unison", unison);
         mCells.setVisible("detune", unison > 1.0f);
         mCells.setVisible("spread", unison > 1.0f);
         mCells.setVisible("pulseWidth", mWaveform == static_cast<int>(dsp::Waveform::Square));
      }

      void OscillatorModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         float screenX = (mX + offsetX) * scale;
         float screenY = (mY + offsetY) * scale;
         const float valueFont = UITheme::kValueFontSize * scale;
         const float labelFont = UITheme::kLabelFontSize * scale;
         const float lineFont = std::max(valueFont, labelFont);
         const float lineH = textLineSpacing(lineFont, scale);

         const float contentTop = screenY + (kTitleBarHeight + kContentTop) * scale;
         const float textX = screenX + 10 * scale;

         char freqText[32];
         formatFrequency(mFrequency, freqText, sizeof(freqText));
         drawText(renderer, textX, textBaselineForLine(contentTop, 0, lineFont, scale),
                  freqText, UITheme::kTextValue, valueFont);

         const char* waveNames[] = { "Sine", "Saw", "Square", "Triangle" };
         drawText(renderer, textX, textBaselineForLine(contentTop, 1, lineFont, scale),
                  waveNames[mWaveform % 4], UITheme::kTextPrimary, labelFont);

         char volText[32];
         snprintf(volText, sizeof(volText), "Level %.0f%%", mVolume * 100.0f);
         drawText(renderer, textX, textBaselineForLine(contentTop, 2, lineFont, scale),
                  volText, UITheme::kTextSecondary, valueFont);

         mExpression.render(renderer, screenX, screenY, scale);
         mCells.render(renderer, screenX, screenY, scale);

         // Mini waveform preview (matches selected shape)
         float wfX = screenX + 10 * scale;
         float wfY = contentTop + lineH * 3.0f;
         float wfW = 70 * scale;
         float wfH = 22 * scale;

         renderer.strokeColor(Color(0.3f, 0.8f, 0.5f, 0.85f));
         renderer.strokeWidth(1.5f * scale);
         float pulseWidth = 0.5f;
         mCells.get("pulseWidth", pulseWidth);
         const auto sampleAt = [this, pulseWidth](float t)
         {
            const bool pulse = mWaveform == static_cast<int>(dsp::Waveform::Square) && pulseWidth != 0.5f;
            return pulse ? (t < pulseWidth ? 1.0f : -1.0f) : waveformSample(mWaveform, t);
         };
         for (int i = 0; i < 24; i++)
         {
            float t1 = (float)i / 24.0f;
            float t2 = (float)(i + 1) / 24.0f;
            float y1 = sampleAt(t1) * 0.45f;
            float y2 = sampleAt(t2) * 0.45f;
            renderer.line(wfX + t1 * wfW, wfY + wfH * 0.5f - y1 * wfH,
                          wfX + t2 * wfW, wfY + wfH * 0.5f - y2 * wfH);
         }
      }

      void OscillatorModule::setControlValue(const std::string& name, float value)
      {
         if (name == "frequency")
            mFrequency = value;
         else if (name == "volume")
            mVolume = value;
         else if (name == "waveform")
            mWaveform = choiceIndex(value, 4);
         else if (!mCells.set(name, value))
            mExpression.set(name, value);
         updateCells();
      }

      float OscillatorModule::getControlValue(const std::string& name) const
      {
         if (name == "frequency")
            return mFrequency;
         if (name == "volume")
            return mVolume;
         if (name == "waveform")
            return static_cast<float>(mWaveform);
         float value = 0.0f;
         return mCells.get(name, value) || mExpression.get(name, value) ? value : 0.0f;
      }

      bool OscillatorModule::handleMouseDown(float worldX, float worldY)
      {
         const float localX = worldX - mX;
         const float localY = worldY - mY;

         if (mExpression.mouseDown(localX, localY) || mCells.mouseDown(localX, localY))
            return true;

         // Click waveform name row to cycle shape
         if (localX >= 10.0f && localX <= mWidth - 10.0f &&
             localY >= kTitleBarHeight + kContentTop + 12.0f && localY <= kTitleBarHeight + kContentTop + 28.0f)
         {
            mWaveform = (mWaveform + 1) % 4;
            updateCells();
            return true;
         }

         // Drag frequency in the upper content area
         if (localX >= 10.0f && localX <= mWidth - 10.0f &&
             localY >= kTitleBarHeight + kContentTop - 4.0f && localY <= kTitleBarHeight + kContentTop + 48.0f)
         {
            mDraggingFreq = true;
            return true;
         }
         return false;
      }

      std::string OscillatorModule::controlNameAt(float worldX, float worldY) const
      {
         const float localX = worldX - mX;
         const float localY = worldY - mY;
         if (localX < 10.0f || localX > mWidth - 10.0f)
            return {};
         const std::string expression = mExpression.controlNameAt(localX, localY);
         if (!expression.empty())
            return expression;
         const std::string cell = mCells.controlNameAt(localX, localY);
         if (!cell.empty())
            return cell;
         if (localY >= kTitleBarHeight + kContentTop + 12.0f && localY <= kTitleBarHeight + kContentTop + 28.0f)
            return "waveform";
         if (localY >= kTitleBarHeight + kContentTop - 4.0f && localY <= kTitleBarHeight + kContentTop + 48.0f)
            return "frequency";
         return {};
      }

      bool OscillatorModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         (void)worldX;
         (void)worldY;
         (void)dx;
         if (mExpression.mouseDrag(dy))
            return true;
         if (mCells.mouseDrag(dy))
         {
            updateCells();
            return true;
         }
         if (!mDraggingFreq)
            return false;

         const float mult = powf(2.0f, -dy * 0.04f);
         mFrequency = std::max(20.0f, std::min(20000.0f, mFrequency * mult));
         return true;
      }

      void OscillatorModule::handleMouseUp()
      {
         mDraggingFreq = false;
         mExpression.mouseUp();
         mCells.mouseUp();
         updateCells();
      }

   }
}
