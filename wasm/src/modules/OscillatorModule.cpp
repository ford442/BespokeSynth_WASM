/**
 * BespokeSynth WASM - Oscillator canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include "BespokeWasm/dsp/VoiceExpression.h"
#include <cmath>
#include <iterator>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kPreviewHeight = 24.0f;
         constexpr float kHeaderHeight = kPreviewHeight + 4.0f;

         std::vector<SliderSpec> oscillatorSpecs()
         {
            const std::vector<const char*> targets(std::begin(dsp::kExpressionTargets), std::end(dsp::kExpressionTargets));
            return slidersForType("oscillator",
                                  {
                                  { "frequency", "Freq", SliderFormat::Hertz, {}, true },
                                  { "volume", "Level", SliderFormat::Percent },
                                  { "waveform", "Wave", SliderFormat::Choice, { "Sine", "Saw", "Square", "Triangle" } },
                                  { "pulseWidth", "Width", SliderFormat::Percent },
                                  { "unison", "Unison", SliderFormat::Integer },
                                  { "detune", "Detune", SliderFormat::Cents },
                                  { "spread", "Spread", SliderFormat::Percent },
                                  { "pressureTarget", "Press", SliderFormat::Choice, targets, false, true },
                                  { "pressureAmount", "Press amt", SliderFormat::Percent },
                                  { "slideTarget", "Slide", SliderFormat::Choice, targets },
                                  { "slideAmount", "Slide amt", SliderFormat::Percent },
                                  });
         }
      }

      OscillatorModule::OscillatorModule(int id)
      : SliderPanelModule(id, "oscillator", "Oscillator", ModuleCategory::Synth, oscillatorSpecs(), 170.0f, kHeaderHeight)
      {
         layoutCells(); // the rows rowShown() leaves out
      }

      bool OscillatorModule::rowShown(int row) const
      {
         const std::string name = mSpecs[static_cast<size_t>(row)].name;
         if (name == "detune" || name == "spread")
            return getControlValue("unison") > 1.0f;
         if (name == "pulseWidth")
            return static_cast<int>(getControlValue("waveform")) == static_cast<int>(dsp::Waveform::Square);
         if (name == "pressureAmount")
            return getControlValue("pressureTarget") >= 1.0f;
         if (name == "slideAmount")
            return getControlValue("slideTarget") >= 1.0f;
         return true;
      }

      void OscillatorModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float x = (mX + offsetX + kSidePad) * scale;
         const float y = (mY + offsetY + headerTop()) * scale;
         const float w = headerWidth() * scale;
         const float h = kPreviewHeight * scale;
         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(x, y, w, h, 2.0f * scale);
         renderer.fill();

         const int waveform = static_cast<int>(getControlValue("waveform"));
         const float pulseWidth = getControlValue("pulseWidth");
         const bool pulse = waveform == static_cast<int>(dsp::Waveform::Square) && pulseWidth != 0.5f;
         const auto sampleAt = [&](float t)
         {
            return pulse ? (t < pulseWidth ? 1.0f : -1.0f) : waveformSample(waveform, t);
         };
         renderer.strokeColor(UITheme::kAccentGreen);
         renderer.strokeWidth(1.5f * scale);
         constexpr int kPieces = 48;
         for (int i = 0; i < kPieces; ++i)
         {
            const float t1 = static_cast<float>(i) / kPieces;
            const float t2 = static_cast<float>(i + 1) / kPieces;
            renderer.line(x + t1 * w, y + h * 0.5f - sampleAt(t1) * h * 0.38f,
                          x + t2 * w, y + h * 0.5f - sampleAt(t2) * h * 0.38f);
         }
      }

      std::string OscillatorModule::controlNameAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x <= headerWidth() && y >= 0.0f && y <= kPreviewHeight)
            return "waveform";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      bool OscillatorModule::handleMouseDown(float worldX, float worldY)
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x <= headerWidth() && y >= 0.0f && y <= kPreviewHeight)
         {
            setControlValue("waveform", static_cast<float>((static_cast<int>(getControlValue("waveform")) + 1) % 4));
            return true;
         }
         return SliderPanelModule::handleMouseDown(worldX, worldY);
      }

   } // namespace wasm
} // namespace bespoke
