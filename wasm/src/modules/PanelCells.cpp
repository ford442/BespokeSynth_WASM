/**
 * BespokeSynth WASM - Small text controls for the hand-drawn module panels
 */

#include "BespokeWasm/modules/PanelCells.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         /** World units a press may wander and still be a click. */
         constexpr float kClickSlop = 3.0f;
         constexpr float kDragRange = 120.0f; // world units for the whole range

         bool logarithmic(const ParamDescriptor& param)
         {
            return param.logarithmic && param.minValue > 0.0f;
         }

         float toPart(const ParamDescriptor& param, float value)
         {
            if (logarithmic(param))
               return std::log(value / param.minValue) / std::log(param.maxValue / param.minValue);
            return (value - param.minValue) / (param.maxValue - param.minValue);
         }

         float fromPart(const ParamDescriptor& param, float part)
         {
            part = std::clamp(part, 0.0f, 1.0f);
            if (logarithmic(param))
               return param.minValue * std::pow(param.maxValue / param.minValue, part);
            return param.minValue + part * (param.maxValue - param.minValue);
         }

         void formatValue(const ParamDescriptor& param, float value, char* text, size_t size)
         {
            if (param.kind == ParamKind::Bool)
               snprintf(text, size, "%s", value >= 0.5f ? "on" : "off");
            else if (param.kind != ParamKind::Float)
               snprintf(text, size, "%d", static_cast<int>(std::lround(value)));
            else if (param.display == ParamDisplay::Millis)
               snprintf(text, size, "%.0f ms", value);
            else if (param.display == ParamDisplay::Percent || param.maxValue <= 1.0f)
               snprintf(text, size, "%.0f%%", value * 100.0f);
            else
               snprintf(text, size, "%.0f", value);
         }
      }

      PanelCells::PanelCells(const char* moduleType)
      {
         if (const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(moduleType))
            mParams = adapter->paramTable();
      }

      void PanelCells::add(const char* name, const char* label, float x, float y, float width)
      {
         if (const ParamDescriptor* param = findParam(mParams, name))
            mCells.push_back({ param, label, x, y, width, param->defaultValue });
      }

      void PanelCells::setVisible(const std::string& name, bool visible)
      {
         for (Cell& cell : mCells)
         {
            if (name == cell.param->name)
               cell.visible = visible;
         }
      }

      const PanelCells::Cell* PanelCells::find(const std::string& name) const
      {
         for (const Cell& cell : mCells)
         {
            if (name == cell.param->name)
               return &cell;
         }
         return nullptr;
      }

      bool PanelCells::set(const std::string& name, float value)
      {
         for (Cell& cell : mCells)
         {
            if (name != cell.param->name)
               continue;
            cell.value = sanitizeParamValue(*cell.param, value);
            if (cell.wholeNumber())
               cell.value = std::round(cell.value);
            return true;
         }
         return false;
      }

      bool PanelCells::get(const std::string& name, float& value) const
      {
         const Cell* cell = find(name);
         if (!cell)
            return false;
         value = cell->value;
         return true;
      }

      void PanelCells::render(Renderer2D& renderer, float screenX, float screenY, float scale) const
      {
         const float font = UITheme::kValueFontSize * scale;
         for (const Cell& cell : mCells)
         {
            if (!cell.visible)
               continue;
            char value[24];
            formatValue(*cell.param, cell.value, value, sizeof(value));
            char text[48];
            snprintf(text, sizeof(text), "%s %s", cell.label, value);
            const bool changed = cell.value != cell.param->defaultValue;
            drawText(renderer, screenX + cell.x * scale, textBaselineFromTop(screenY + cell.y * scale, font), text,
                     changed ? UITheme::kTextValue : UITheme::kTextSecondary, font);
         }
      }

      int PanelCells::cellAt(float localX, float localY) const
      {
         for (size_t i = 0; i < mCells.size(); ++i)
         {
            const Cell& cell = mCells[i];
            if (cell.visible && localX >= cell.x && localX < cell.x + cell.width && localY >= cell.y && localY < cell.y + kCellHeight)
               return static_cast<int>(i);
         }
         return -1;
      }

      std::string PanelCells::controlNameAt(float localX, float localY) const
      {
         const int cell = cellAt(localX, localY);
         return cell < 0 ? std::string() : std::string(mCells[static_cast<size_t>(cell)].param->name);
      }

      bool PanelCells::mouseDown(float localX, float localY)
      {
         mActive = cellAt(localX, localY);
         mDragged = 0.0f;
         if (mActive < 0)
            return false;
         const Cell& cell = mCells[static_cast<size_t>(mActive)];
         mDragStart = toPart(*cell.param, cell.value);
         return true;
      }

      bool PanelCells::mouseDrag(float dy)
      {
         if (mActive < 0)
            return false;
         const bool wasDrag = std::fabs(mDragged) > kClickSlop;
         mDragged += dy;
         Cell& cell = mCells[static_cast<size_t>(mActive)];
         if (wasDrag || std::fabs(mDragged) > kClickSlop)
            set(cell.param->name, fromPart(*cell.param, mDragStart - mDragged / kDragRange));
         return true;
      }

      void PanelCells::mouseUp()
      {
         if (mActive < 0)
            return;
         Cell& cell = mCells[static_cast<size_t>(mActive)];
         mActive = -1;
         if (std::fabs(mDragged) > kClickSlop || !cell.wholeNumber())
            return;
         cell.value = cell.value >= cell.param->maxValue ? cell.param->minValue : cell.value + 1.0f;
      }

   } // namespace wasm
} // namespace bespoke
