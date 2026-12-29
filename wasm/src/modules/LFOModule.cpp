/**
 * BespokeSynth WASM - LFO canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kWaveHeight = 30.0f;
         constexpr float kHeaderHeight = kWaveHeight + 4.0f;
      }

      LFOModule::LFOModule(int id)
      : SliderPanelModule(id, "lfo", "LFO", ModuleCategory::Modulator,
                          slidersForType("lfo",
                                         {
                                         { "rate", "Rate", SliderFormat::HertzFine, {}, true },
                                         { "depth", "Depth", SliderFormat::Percent },
                                         { "shape", "Shape", SliderFormat::Choice, { "Sine", "Triangle", "Saw", "Square" } },
                                         }),
                          140.0f, kHeaderHeight)
      {
      }

      void LFOModule::waveRect(float& x, float& y, float& w, float& h) const
      {
         x = mX + kSidePad;
         y = mY + headerTop();
         w = headerWidth();
         h = kWaveHeight;
      }

      void LFOModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         waveRect(x, y, w, h);
         const float wfX = (x + offsetX) * scale;
         const float wfY = (y + offsetY) * scale;
         const float wfW = w * scale;
         const float wfH = h * scale;
         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(wfX, wfY, wfW, wfH, 2.0f * scale);
         renderer.fill();

         const int shape = static_cast<int>(getControlValue("shape"));
         const float depth = getControlValue("depth");
         const float mid = wfY + wfH * 0.5f;
         const float amplitude = wfH * 0.4f * depth;
         renderer.strokeColor(UITheme::kAccentAmber);
         renderer.strokeWidth(1.5f * scale);
         constexpr int kPieces = 32;
         for (int i = 0; i < kPieces; ++i)
         {
            const float t1 = static_cast<float>(i) / kPieces;
            const float t2 = static_cast<float>(i + 1) / kPieces;
            renderer.line(wfX + t1 * wfW, mid - waveformSample(shape, t1) * amplitude,
                          wfX + t2 * wfW, mid - waveformSample(shape, t2) * amplitude);
         }
         // While it plays: a dot riding the wave at the LFO's phase.
         if (mLivePhase >= 0.0f)
         {
            const float phase = std::min(mLivePhase, 1.0f);
            renderer.fillColor(UITheme::kTextPrimary);
            renderer.circle(wfX + phase * wfW, mid - waveformSample(shape, phase) * amplitude, std::max(1.5f, 3.0f * scale));
            renderer.fill();
         }
      }

      std::string LFOModule::controlNameAt(float worldX, float worldY) const
      {
         // The wave is the shape's picture.
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         waveRect(x, y, w, h);
         if (worldX >= x && worldX <= x + w && worldY >= y && worldY <= y + h)
            return "shape";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

   } // namespace wasm
} // namespace bespoke
