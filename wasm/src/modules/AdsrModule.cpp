/**
 * BespokeSynth WASM - ADSR canvas module UI
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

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
         constexpr float kSummaryHeight = 12.0f;

         /** Below the port rows, so nothing sits on the Gate label. */
         constexpr float kContentTop = Module::kTitleBarHeight + Module::kPortTopOffset + Module::kPortSpacing + 8.0f;
      }

      AdsrModule::AdsrModule(int id)
      : Module(id, "adsr", "ADSR", ModuleCategory::AudioEffect)
      {
         const float cellY = kContentTop + kGraphHeight + UITheme::kSpaceSm + kSummaryHeight + UITheme::kSpaceXs;
         mCells.add("legato", "Legato", 10.0f, cellY, 70.0f);
         setSize(150, cellY + PanelCells::kCellHeight + UITheme::kSpaceMd);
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
         x = mX + 10.0f;
         y = mY + kContentTop;
         w = mWidth - 20.0f;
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
         const float sustainY = bottom - (bottom - top) * std::clamp(mSustain, 0.0f, 1.0f);
         xs[0] = x;
         xs[1] = xs[0] + width(mAttack, kMaxAttackMs);
         xs[2] = xs[1] + width(mDecay, kMaxDecayMs);
         xs[3] = xs[2] + w * kPlateauShare;
         xs[4] = xs[3] + width(mRelease, kMaxReleaseMs);
         ys[0] = bottom;
         ys[1] = top;
         ys[2] = sustainY;
         ys[3] = sustainY;
         ys[4] = bottom;
      }

      void AdsrModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         const float screenX = (mX + offsetX) * scale;
         const float screenY = (mY + offsetY) * scale;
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

         char line[64];
         snprintf(line, sizeof(line), "A %.0f  D %.0f  S %.0f%%  R %.0f ms", mAttack, mDecay, mSustain * 100.0f, mRelease);
         const float font = UITheme::kSmallFontSize * scale;
         drawText(renderer, sx(gx), textBaselineCentered(sy(gy + gh + UITheme::kSpaceSm + kSummaryHeight * 0.5f), font), line,
                  UITheme::kTextSecondary, font);
         mCells.render(renderer, screenX, screenY, scale);
      }

      std::string AdsrModule::controlNameAt(float worldX, float worldY) const
      {
         const std::string cell = mCells.controlNameAt(worldX - mX, worldY - mY);
         if (!cell.empty())
            return cell;
         float gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
         graphRect(gx, gy, gw, gh);
         if (worldX < gx || worldX > gx + gw || worldY < gy || worldY > gy + gh + UITheme::kSpaceSm + kSummaryHeight)
            return {};
         // Each stretch of the envelope is the control that shapes it (the summary line under it too).
         float xs[5], ys[5];
         graphPoints(xs, ys);
         if (worldX < xs[1])
            return "attack";
         if (worldX < xs[2])
            return "decay";
         return worldX < xs[3] ? "sustain" : "release";
      }

      void AdsrModule::setControlValue(const std::string& name, float value)
      {
         if (name == "attack")
            mAttack = value;
         else if (name == "decay")
            mDecay = value;
         else if (name == "sustain")
            mSustain = value;
         else if (name == "release")
            mRelease = value;
         else
            mCells.set(name, value);
      }

      float AdsrModule::getControlValue(const std::string& name) const
      {
         if (name == "attack")
            return mAttack;
         if (name == "decay")
            return mDecay;
         if (name == "sustain")
            return mSustain;
         if (name == "release")
            return mRelease;
         float value = 0.0f;
         return mCells.get(name, value) ? value : 0.0f;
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
            mAttack = timeFrom(worldX - xs[0], kMaxAttackMs);
         }
         else if (mDragHandle == 2)
         {
            mDecay = timeFrom(worldX - xs[1], kMaxDecayMs);
            mSustain = std::clamp((ys[0] - worldY) / (ys[0] - ys[1]), 0.0f, 1.0f);
         }
         else if (mDragHandle == 4)
         {
            mRelease = timeFrom(worldX - xs[3], kMaxReleaseMs);
         }
      }

      bool AdsrModule::handleMouseDown(float worldX, float worldY)
      {
         if (mCells.mouseDown(worldX - mX, worldY - mY))
            return true;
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
         return mDragHandle >= 0;
      }

      bool AdsrModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         (void)dx;
         if (mDragHandle >= 0)
         {
            dragHandle(worldX, worldY);
            return true;
         }
         return mCells.mouseDrag(dy);
      }

      void AdsrModule::handleMouseUp()
      {
         mDragHandle = -1;
         mCells.mouseUp();
      }

   }
}
