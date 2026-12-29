/**
 * BespokeSynth WASM - EQ canvas UI (sliders and response curve)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/adapters/EqModuleAdapter.h"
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
         constexpr float kMinHz = 20.0f;
         constexpr float kSpan = 1000.0f; // the curve runs 20 Hz .. 20 kHz, log-spaced
         constexpr float kPointRadius = 4.0f;
         constexpr float kGrabRadius = 9.0f;
         const char* const kBandFreq[kEqBands] = { "lowFreq", "midFreq", "hiMidFreq", "highFreq" };
         const char* const kBandGain[kEqBands] = { "lowGain", "midGain", "hiMidGain", "highGain" };
      }

      EqModule::EqModule(int id, std::vector<SliderSpec> specs, ParamTable params)
      : SliderPanelModule(id, "eq", "EQ", ModuleCategory::AudioEffect, std::move(specs), 180.0f, kCurveHeight + 6.0f)
      , mParams(params)
      {
      }

      void EqModule::curveRect(float& x, float& y, float& w, float& h) const
      {
         x = mX + kSidePad;
         y = mY + headerTop();
         w = headerWidth();
         h = kCurveHeight;
      }

      void EqModule::bandPoint(int band, float& x, float& y) const
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float freq = std::max(kMinHz, getControlValue(kBandFreq[band]));
         const float gain = std::clamp(getControlValue(kBandGain[band]), -kRangeDb, kRangeDb);
         x = cx + cw * std::clamp(std::log(freq / kMinHz) / std::log(kSpan), 0.0f, 1.0f);
         y = cy + ch * 0.5f * (1.0f - gain / kRangeDb);
      }

      int EqModule::bandAt(float worldX, float worldY) const
      {
         int nearest = -1;
         float best = kGrabRadius * kGrabRadius;
         for (int band = 0; band < kEqBands; ++band)
         {
            float x = 0.0f, y = 0.0f;
            bandPoint(band, x, y);
            const float distance = (worldX - x) * (worldX - x) + (worldY - y) * (worldY - y);
            if (distance <= best)
            {
               best = distance;
               nearest = band;
            }
         }
         return nearest;
      }

      bool EqModule::handleMouseDown(float worldX, float worldY)
      {
         mDragBand = bandAt(worldX, worldY);
         if (mDragBand < 0)
            return SliderPanelModule::handleMouseDown(worldX, worldY);
         float x = 0.0f, y = 0.0f;
         bandPoint(mDragBand, x, y);
         mGrabX = x - worldX;
         mGrabY = y - worldY;
         return true;
      }

      bool EqModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         if (mDragBand < 0)
            return SliderPanelModule::handleMouseDrag(worldX, worldY, dx, dy);
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float across = std::clamp((worldX + mGrabX - cx) / cw, 0.0f, 1.0f);
         const float up = std::clamp(1.0f - (worldY + mGrabY - cy) / (ch * 0.5f), -1.0f, 1.0f);
         // setControlValue clamps to the band's own range.
         setControlValue(kBandFreq[mDragBand], kMinHz * std::pow(kSpan, across));
         setControlValue(kBandGain[mDragBand], up * kRangeDb);
         return true;
      }

      void EqModule::handleMouseUp()
      {
         mDragBand = -1;
         SliderPanelModule::handleMouseUp();
      }

      std::string EqModule::controlNameAt(float worldX, float worldY) const
      {
         const int band = bandAt(worldX, worldY);
         return band < 0 ? SliderPanelModule::controlNameAt(worldX, worldY) : std::string(kBandGain[band]);
      }

      void EqModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         EqParams params;
         for (const ParamDescriptor& param : mParams)
            writeParam(&params, param, getControlValue(param.name));
         float curve[kPoints];
         for (int i = 0; i < kPoints; ++i)
         {
            const float freq = kMinHz * std::pow(kSpan, static_cast<float>(i) / static_cast<float>(kPoints - 1));
            curve[i] = EqModuleAdapter::responseDb(params, freq, kDisplayRate);
         }
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         curveRect(x, y, w, h);
         WidgetPainter(renderer).drawResponseCurve((x + offsetX) * scale, (y + offsetY) * scale, w * scale, h * scale,
                                                   curve, kPoints, kRangeDb, UITheme::kAccentCyan);
         for (int band = 0; band < kEqBands; ++band)
         {
            float px = 0.0f, py = 0.0f;
            bandPoint(band, px, py);
            renderer.fillColor(band == mDragBand ? UITheme::kAccentAmber : UITheme::kAccentCyan);
            renderer.circle((px + offsetX) * scale, (py + offsetY) * scale, kPointRadius * scale);
            renderer.fill();
         }
      }

   } // namespace wasm
} // namespace bespoke
