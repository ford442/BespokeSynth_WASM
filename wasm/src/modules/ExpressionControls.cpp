/**
 * BespokeSynth WASM - Pressure and slide rows of the hand-drawn synth panels
 */

#include "BespokeWasm/modules/ExpressionControls.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmParams.h"
#include "BespokeWasm/dsp/VoiceExpression.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr int kTargetCount = static_cast<int>(std::size(dsp::kExpressionTargets));
         constexpr const char* kCellLabels[2] = { "Press", "Slide" };
         constexpr const char* kTargetNames[2] = { "pressureTarget", "slideTarget" };
         constexpr const char* kAmountNames[2] = { "pressureAmount", "slideAmount" };
         /** World units a press may wander and still be a click. */
         constexpr float kClickSlop = 3.0f;
         constexpr float kDragRange = 80.0f; // world units for the whole amount range
      }

      bool ExpressionControls::set(const std::string& name, float value)
      {
         for (int i = 0; i < 2; ++i)
         {
            if (name == kTargetNames[i])
            {
               mCells[i].target = choiceIndex(std::round(value), kTargetCount);
               return true;
            }
            if (name == kAmountNames[i])
            {
               mCells[i].amount = std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 1.0f;
               return true;
            }
         }
         return false;
      }

      bool ExpressionControls::get(const std::string& name, float& value) const
      {
         for (int i = 0; i < 2; ++i)
         {
            if (name == kTargetNames[i])
            {
               value = static_cast<float>(mCells[i].target);
               return true;
            }
            if (name == kAmountNames[i])
            {
               value = mCells[i].amount;
               return true;
            }
         }
         return false;
      }

      void ExpressionControls::place(Cell cell, float x, float y)
      {
         mCells[cell].x = x;
         mCells[cell].y = y;
      }

      void ExpressionControls::render(Renderer2D& renderer, float screenX, float screenY, float scale) const
      {
         const float font = UITheme::kValueFontSize * scale;
         for (int i = 0; i < 2; ++i)
         {
            const Dimension& cell = mCells[i];
            const float x = screenX + cell.x * scale;
            const float y = screenY + cell.y * scale;
            const bool on = cell.target != 0;
            char text[32];
            snprintf(text, sizeof(text), "%s %s", kCellLabels[i], dsp::kExpressionTargets[cell.target]);
            drawText(renderer, x, textBaselineFromTop(y, font), text,
                     on ? UITheme::kTextValue : UITheme::kTextSecondary, font);
            if (!on)
               continue;
            renderer.fillColor(Color(0.3f, 0.8f, 0.5f, 0.85f));
            renderer.rect(x, y + (kCellHeight - 1.5f) * scale, std::max(1.0f, (kCellWidth - 4.0f) * cell.amount * scale), 1.5f * scale);
            renderer.fill();
         }
      }

      ExpressionControls::Cell ExpressionControls::cellAt(float localX, float localY) const
      {
         for (int i = 0; i < 2; ++i)
         {
            const Dimension& cell = mCells[i];
            if (localX >= cell.x && localX < cell.x + kCellWidth && localY >= cell.y && localY < cell.y + kCellHeight)
               return static_cast<Cell>(i);
         }
         return None;
      }

      std::string ExpressionControls::controlNameAt(float localX, float localY) const
      {
         const Cell cell = cellAt(localX, localY);
         if (cell == None)
            return {};
         // The amount has nothing to scale until a target is set.
         return mCells[cell].target == 0 ? kTargetNames[cell] : kAmountNames[cell];
      }

      bool ExpressionControls::mouseDown(float localX, float localY)
      {
         mActive = cellAt(localX, localY);
         mDragged = 0.0f;
         return mActive != None;
      }

      bool ExpressionControls::mouseDrag(float dy)
      {
         if (mActive == None)
            return false;
         const float before = std::fabs(mDragged);
         mDragged += dy;
         if (std::max(before, std::fabs(mDragged)) > kClickSlop && mCells[mActive].target != 0)
            mCells[mActive].amount = std::clamp(mCells[mActive].amount - dy / kDragRange, 0.0f, 1.0f);
         return true;
      }

      void ExpressionControls::mouseUp()
      {
         if (mActive != None && std::fabs(mDragged) <= kClickSlop)
            mCells[mActive].target = (mCells[mActive].target + 1) % kTargetCount;
         mActive = None;
      }

   } // namespace wasm
} // namespace bespoke
