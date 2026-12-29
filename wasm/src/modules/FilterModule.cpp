/**
 * BespokeSynth WASM - Filter canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cmath>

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
         constexpr float kCurveHeight = 42.0f;
         constexpr float kHeaderHeight = kCurveHeight + 4.0f;
      }

      FilterModule::FilterModule(int id)
      : SliderPanelModule(id, "filter", "Filter", ModuleCategory::AudioEffect,
                          slidersForType("filter",
                                         {
                                         { "type", "Type", SliderFormat::Choice, { "Low-pass", "High-pass", "Band-pass" } },
                                         { "cutoff", "Cutoff", SliderFormat::Hertz, {}, true },
                                         { "resonance", "Reso", SliderFormat::Decimal },
                                         }),
                          150.0f, kHeaderHeight)
      {
      }

      void FilterModule::curveRect(float& x, float& y, float& w, float& h) const
      {
         x = mX + kSidePad;
         y = mY + headerTop();
         w = headerWidth();
         h = kCurveHeight;
      }

      void FilterModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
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

      float FilterModule::responseDb(float hz) const
      {
         // A two-pole section: flat in the pass band, 12 dB an octave past the cutoff, a peak of Q at it.
         const float r = hz / std::max(1.0f, getControlValue("cutoff"));
         const float q = 0.6f + std::clamp(getControlValue("resonance"), 0.0f, 1.0f) * 7.4f;
         const float denominator = std::sqrt((1.0f - r * r) * (1.0f - r * r) + (r / q) * (r / q));
         const int type = static_cast<int>(getControlValue("type"));
         const float numerator = type == 1 ? r * r : (type == 2 ? r / q : 1.0f);
         return 20.0f * std::log10(std::max(1.0e-6f, numerator / std::max(1.0e-6f, denominator)));
      }

      void FilterModule::curvePoint(float& x, float& y) const
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float cutoff = std::clamp(getControlValue("cutoff"), kCurveMinHz, kCurveMaxHz);
         x = cx + std::log(cutoff / kCurveMinHz) / std::log(kCurveMaxHz / kCurveMinHz) * cw;
         // Up the box by the resonance itself, so the whole range is reachable whatever the type.
         const float resonance = std::clamp(getControlValue("resonance"), 0.0f, 1.0f);
         y = cy + ch * (1.0f - (kPointFloor + (1.0f - 2.0f * kPointFloor) * resonance));
      }

      void FilterModule::setFromCurve(float worldX, float worldY)
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         const float across = std::clamp((worldX - cx) / cw, 0.0f, 1.0f);
         const float up = std::clamp(1.0f - (worldY - cy) / ch, 0.0f, 1.0f);
         setControlValue("cutoff", kCurveMinHz * std::pow(kCurveMaxHz / kCurveMinHz, across));
         setControlValue("resonance", std::clamp((up - kPointFloor) / (1.0f - 2.0f * kPointFloor), 0.0f, 1.0f));
      }

      bool FilterModule::handleMouseDown(float worldX, float worldY)
      {
         // Only the point is grabbed: a press elsewhere on the curve names the cutoff (MIDI learn,
         // a modulation cable) but moves nothing.
         float px = 0.0f, py = 0.0f;
         curvePoint(px, py);
         if (std::hypot(worldX - px, worldY - py) <= kPointGrabRadius)
         {
            mDraggingCurve = true;
            return true;
         }
         return SliderPanelModule::handleMouseDown(worldX, worldY);
      }

      bool FilterModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         if (!mDraggingCurve)
            return SliderPanelModule::handleMouseDrag(worldX, worldY, dx, dy);
         setFromCurve(worldX, worldY);
         return true;
      }

      void FilterModule::handleMouseUp()
      {
         mDraggingCurve = false;
         SliderPanelModule::handleMouseUp();
      }

      std::string FilterModule::controlNameAt(float worldX, float worldY) const
      {
         float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
         curveRect(cx, cy, cw, ch);
         if (worldX >= cx && worldX <= cx + cw && worldY >= cy && worldY <= cy + ch)
            return "cutoff";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

   } // namespace wasm
} // namespace bespoke
