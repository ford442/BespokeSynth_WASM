/**
 * BespokeSynth WASM - ADSR canvas module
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
         // Descriptor ranges (AdsrModuleAdapter): 1 ms up to these.
         constexpr float kMaxAttackMs = 2000.0f;
         constexpr float kMaxDecayMs = 2000.0f;
         constexpr float kMaxReleaseMs = 4000.0f;
         /** Share of the graph's width a time segment has at the top of its range, and the plateau's. */
         constexpr float kSegmentShare = 0.26f;
         constexpr float kPlateauShare = 0.22f;
         /** A segment at the bottom of its range keeps this much of its width, so its handle stays apart. */
         constexpr float kSegmentFloor = 0.08f;
         constexpr float kHandleGrabRadius = 8.0f;
         constexpr float kGraphHeight = 40.0f;
         constexpr float kHeaderHeight = kGraphHeight + 4.0f;
      }

      AdsrModule::AdsrModule(int id)
      : SliderPanelModule(id, "adsr", "ADSR", ModuleCategory::AudioEffect,
                          slidersForType("adsr",
                                         {
                                         { "attack", "Attack", SliderFormat::Millis, {}, true },
                                         { "decay", "Decay", SliderFormat::Millis, {}, true },
                                         { "sustain", "Sustain", SliderFormat::Percent },
                                         { "release", "Release", SliderFormat::Millis, {}, true },
                                         { "legato", "Legato", SliderFormat::Integer },
                                         }),
                          160.0f, kHeaderHeight)
      {
      }

      float AdsrModule::timePosition(float ms, float maxMs)
      {
         return std::clamp(std::log(std::max(ms, 1.0f)) / std::log(maxMs), 0.0f, 1.0f);
      }

      float AdsrModule::timeAt(float position, float maxMs)
      {
         return std::pow(maxMs, std::clamp(position, 0.0f, 1.0f));
      }

      void AdsrModule::graphRect(float& x, float& y, float& w, float& h) const
      {
         x = mX + kSidePad;
         y = mY + headerTop();
         w = headerWidth();
         h = kGraphHeight;
      }

      void AdsrModule::graphPoints(float xs[5], float ys[5]) const
      {
         float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         graphRect(x, y, w, h);
         const auto width = [&](float ms, float maxMs)
         {
            return w * kSegmentShare * (kSegmentFloor + (1.0f - kSegmentFloor) * timePosition(ms, maxMs));
         };
         const float top = y + 4.0f;
         const float bottom = y + h - 3.0f;
         const float sustainY = bottom - (bottom - top) * std::clamp(getControlValue("sustain"), 0.0f, 1.0f);
         xs[0] = x;
         xs[1] = xs[0] + width(getControlValue("attack"), kMaxAttackMs);
         xs[2] = xs[1] + width(getControlValue("decay"), kMaxDecayMs);
         xs[3] = xs[2] + w * kPlateauShare;
         xs[4] = xs[3] + width(getControlValue("release"), kMaxReleaseMs);
         ys[0] = bottom;
         ys[1] = top;
         ys[2] = sustainY;
         ys[3] = sustainY;
         ys[4] = bottom;
      }

      void AdsrModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const auto sx = [&](float worldX)
         {
            return (worldX + offsetX) * scale;
         };
         const auto sy = [&](float worldY)
         {
            return (worldY + offsetY) * scale;
         };

         // The envelope: drag the points to set attack, decay and sustain, and release.
         float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
         graphRect(gx, gy, gw, gh);
         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(sx(gx), sy(gy), gw * scale, gh * scale, 2.0f * scale);
         renderer.fill();
         float xs[5], ys[5];
         graphPoints(xs, ys);
         renderer.strokeColor(UITheme::kSliderFill);
         renderer.strokeWidth(1.5f * scale);
         for (int i = 0; i < 4; ++i)
            renderer.line(sx(xs[i]), sy(ys[i]), sx(xs[i + 1]), sy(ys[i + 1]));
         const float handle = std::max(2.0f, 3.0f * scale);
         for (const int point : { 1, 2, 4 })
         {
            renderer.fillColor(mDragHandle == point ? UITheme::kTextPrimary : UITheme::kSliderFill);
            renderer.circle(sx(xs[point]), sy(ys[point]), handle);
            renderer.fill();
            renderer.strokeColor(UITheme::kTextPrimary);
            renderer.strokeWidth(1.0f);
            renderer.circle(sx(xs[point]), sy(ys[point]), handle);
            renderer.stroke();
         }

         // While it plays: where the envelope is, a quarter of the phase per stage.
         if (mLivePhase >= 0.0f)
         {
            const float place = std::min(mLivePhase, 0.9999f) * 4.0f;
            const int stage = static_cast<int>(place);
            const float along = place - static_cast<float>(stage);
            renderer.fillColor(UITheme::kTextPrimary);
            renderer.circle(sx(xs[stage] + (xs[stage + 1] - xs[stage]) * along),
                            sy(ys[stage] + (ys[stage + 1] - ys[stage]) * along), std::max(1.5f, 2.5f * scale));
            renderer.fill();
         }
      }

      std::string AdsrModule::controlNameAt(float worldX, float worldY) const
      {
         float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
         graphRect(gx, gy, gw, gh);
         if (worldX < gx || worldX > gx + gw || worldY < gy || worldY > gy + gh)
            return SliderPanelModule::controlNameAt(worldX, worldY);
         // Each stretch of the envelope is the control that shapes it.
         float xs[5], ys[5];
         graphPoints(xs, ys);
         if (worldX < xs[1])
            return "attack";
         if (worldX < xs[2])
            return "decay";
         return worldX < xs[3] ? "sustain" : "release";
      }

      void AdsrModule::dragHandle(float worldX, float worldY)
      {
         float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
         graphRect(gx, gy, gw, gh);
         float xs[5], ys[5];
         graphPoints(xs, ys);
         const auto timeFrom = [&](float width, float maxMs)
         {
            const float position = (width / (gw * kSegmentShare) - kSegmentFloor) / (1.0f - kSegmentFloor);
            return timeAt(position, maxMs);
         };
         if (mDragHandle == 1)
         {
            setControlValue("attack", timeFrom(worldX - xs[0], kMaxAttackMs));
         }
         else if (mDragHandle == 2)
         {
            setControlValue("decay", timeFrom(worldX - xs[1], kMaxDecayMs));
            setControlValue("sustain", std::clamp((ys[0] - worldY) / (ys[0] - ys[1]), 0.0f, 1.0f));
         }
         else if (mDragHandle == 4)
         {
            setControlValue("release", timeFrom(worldX - xs[3], kMaxReleaseMs));
         }
      }

      bool AdsrModule::handleMouseDown(float worldX, float worldY)
      {
         float xs[5], ys[5];
         graphPoints(xs, ys);
         float nearest = kHandleGrabRadius;
         mDragHandle = -1;
         for (const int point : { 1, 2, 4 })
         {
            const float distance = std::hypot(worldX - xs[point], worldY - ys[point]);
            if (distance <= nearest)
            {
               nearest = distance;
               mDragHandle = point;
            }
         }
         return mDragHandle >= 0 || SliderPanelModule::handleMouseDown(worldX, worldY);
      }

      bool AdsrModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         if (mDragHandle < 0)
            return SliderPanelModule::handleMouseDrag(worldX, worldY, dx, dy);
         dragHandle(worldX, worldY);
         return true;
      }

      void AdsrModule::handleMouseUp()
      {
         mDragHandle = -1;
         SliderPanelModule::handleMouseUp();
      }

   } // namespace wasm
} // namespace bespoke
