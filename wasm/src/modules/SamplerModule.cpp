/**
 * BespokeSynth WASM - Sampler canvas module
 *
 * The waveform carries four markers: start and end are dragged in its top half, the loop's in its
 * bottom half.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/dsp/VoiceExpression.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kWaveformHeight = 48.0f;
         constexpr float kPanelWidth = 260.0f;
         /** The square grabbed at the top (start, end) or bottom (loop) of a marker's line. */
         constexpr float kHandleSize = 6.0f;
         /** How far the pointer may be off the waveform's ends and still take a marker there. */
         constexpr float kEdgeSlop = 4.0f;
         /** Start stays this far before end, in the sample's length. */
         constexpr float kMinRegion = 0.005f;

         std::vector<SliderSpec> samplerSpecs()
         {
            const std::vector<const char*> targets(std::begin(dsp::kExpressionTargets), std::end(dsp::kExpressionTargets));
            return slidersForType("sampler",
                                  {
                                  { "volume", "Level", SliderFormat::Percent },
                                  { "mode", "Mode", SliderFormat::Choice, { "One-shot", "Loop", "Gate" } },
                                  { "start", "Start", SliderFormat::Percent },
                                  { "end", "End", SliderFormat::Percent },
                                  { "loopStart", "Loop start", SliderFormat::Percent },
                                  { "loopEnd", "Loop end", SliderFormat::Percent },
                                  { "root", "Root note", SliderFormat::Integer },
                                  { "pressureTarget", "Press", SliderFormat::Choice, targets, false, true },
                                  { "pressureAmount", "Press amt", SliderFormat::Percent },
                                  { "slideTarget", "Slide", SliderFormat::Choice, targets },
                                  { "slideAmount", "Slide amt", SliderFormat::Percent },
                                  { "release", "Release", SliderFormat::Millis, {}, true },
                                  { "loopCrossfade", "Loop xfade", SliderFormat::Millis },
                                  });
         }
      }

      SamplerModule::SamplerModule(int id)
      : SamplePanelModule(id, "sampler", "Sampler", ModuleCategory::Synth, samplerSpecs(), kPanelWidth, nullptr, {},
                          kWaveformHeight)
      {
         layoutCells(); // the rows rowShown() leaves out
      }

      bool SamplerModule::rowShown(int row) const
      {
         const std::string name = mSpecs[static_cast<size_t>(row)].name;
         if (name == "pressureAmount")
            return getControlValue("pressureTarget") >= 1.0f;
         if (name == "slideAmount")
            return getControlValue("slideTarget") >= 1.0f;
         return true;
      }

      bool SamplerModule::markerHandle(const std::string& name, float& x, float& y) const
      {
         const bool region = name == "start" || name == "end";
         if (!region && name != "loopStart" && name != "loopEnd")
            return false;
         float wx = 0.0f, wy = 0.0f, ww = 0.0f, wh = 0.0f;
         waveRect(wx, wy, ww, wh);
         x = wx + std::clamp(getControlValue(name), 0.0f, 1.0f) * ww;
         y = region ? wy + kHandleSize * 0.5f : wy + wh - kHandleSize * 0.5f;
         return true;
      }

      void SamplerModule::renderMarkers(Renderer2D& renderer, float waveX, float waveY, float waveW, float waveH, float scale)
      {
         const auto at = [&](const char* name)
         {
            return waveX + std::clamp(getControlValue(name), 0.0f, 1.0f) * waveW;
         };
         const float half = waveH * 0.5f;
         const float handle = kHandleSize * scale;
         const float line = std::max(1.0f, 1.5f * scale);

         const float startX = at("start");
         const float endX = at("end");
         renderer.fillColor(Color(UITheme::kAccentAmber.r, UITheme::kAccentAmber.g, UITheme::kAccentAmber.b, 0.18f));
         renderer.rect(startX, waveY, std::max(1.0f, endX - startX), waveH);
         renderer.fill();

         // The loop only sounds in Loop mode; its markers are dim otherwise.
         const bool looping = static_cast<int>(getControlValue("mode")) == 1;
         const Color loop(UITheme::kAccentCyan.r, UITheme::kAccentCyan.g, UITheme::kAccentCyan.b, looping ? 1.0f : 0.45f);
         const float loopStartX = at("loopStart");
         const float loopEndX = at("loopEnd");
         if (looping)
         {
            renderer.fillColor(Color(loop.r, loop.g, loop.b, 0.16f));
            renderer.rect(loopStartX, waveY + half, std::max(1.0f, loopEndX - loopStartX), half);
            renderer.fill();
         }

         const auto marker = [&](float x, float top, float handleTop, const Color& color)
         {
            renderer.fillColor(color);
            renderer.rect(std::clamp(x - line * 0.5f, waveX, waveX + waveW - line), top, line, half);
            renderer.fill();
            renderer.rect(std::clamp(x - handle * 0.5f, waveX, waveX + waveW - handle), handleTop, handle, handle);
            renderer.fill();
         };
         marker(startX, waveY, waveY, UITheme::kAccentAmber);
         marker(endX, waveY, waveY, UITheme::kAccentAmber);
         marker(loopStartX, waveY + half, waveY + waveH - handle, loop);
         marker(loopEndX, waveY + half, waveY + waveH - handle, loop);
      }

      const char* SamplerModule::markerAt(float worldX, float worldY) const
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         waveRect(x, y, w, h);
         if (worldX < x - kEdgeSlop || worldX > x + w + kEdgeSlop || worldY < y || worldY > y + h)
            return nullptr;
         const bool top = worldY < y + h * 0.5f;
         const char* first = top ? "start" : "loopStart";
         const char* last = top ? "end" : "loopEnd";
         const float position = (worldX - x) / std::max(1.0f, w);
         const float toFirst = std::fabs(position - getControlValue(first));
         const float toLast = std::fabs(position - getControlValue(last));
         if (toFirst == toLast) // both markers in one place: the side of the press picks
            return position < getControlValue(first) ? first : last;
         return toFirst < toLast ? first : last;
      }

      void SamplerModule::dragMarker(float worldX)
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         waveRect(x, y, w, h);
         float value = std::clamp((worldX - x) / std::max(1.0f, w), 0.0f, 1.0f);
         // A start never passes its end.
         if (std::strcmp(mDragMarker, "start") == 0)
            value = std::min(value, std::max(0.0f, getControlValue("end") - kMinRegion));
         else if (std::strcmp(mDragMarker, "end") == 0)
            value = std::max(value, std::min(1.0f, getControlValue("start") + kMinRegion));
         else if (std::strcmp(mDragMarker, "loopStart") == 0)
            value = std::min(value, std::max(0.0f, getControlValue("loopEnd") - kMinRegion));
         else
            value = std::max(value, std::min(1.0f, getControlValue("loopStart") + kMinRegion));
         setControlValue(mDragMarker, value);
      }

      bool SamplerModule::handleMouseDown(float worldX, float worldY)
      {
         mDragMarker = markerAt(worldX, worldY);
         if (!mDragMarker)
            return SamplePanelModule::handleMouseDown(worldX, worldY);
         dragMarker(worldX);
         return true;
      }

      bool SamplerModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         if (!mDragMarker)
            return SamplePanelModule::handleMouseDrag(worldX, worldY, dx, dy);
         dragMarker(worldX);
         return true;
      }

      void SamplerModule::handleMouseUp()
      {
         mDragMarker = nullptr;
         SamplePanelModule::handleMouseUp();
      }

      std::string SamplerModule::controlNameAt(float worldX, float worldY) const
      {
         const char* marker = markerAt(worldX, worldY);
         return marker ? std::string(marker) : SamplePanelModule::controlNameAt(worldX, worldY);
      }

   } // namespace wasm
} // namespace bespoke
