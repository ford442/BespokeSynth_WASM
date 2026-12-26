/**
 * BespokeSynth WASM - Generic slider-panel canvas UI
 */

#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kPortStep = 15.0f;
      }

      namespace
      {
         /** The descriptor's widget; Auto makes a two-way Bool a Toggle (the panel resolves the rest). */
         ParamWidget widgetFor(const ParamDescriptor& param)
         {
            if (param.widget != ParamWidget::Auto)
               return param.widget;
            const bool twoWay = param.kind == ParamKind::Bool || param.kind == ParamKind::Choice1;
            return twoWay && param.minValue == 0.0f && param.maxValue == 1.0f ? ParamWidget::Toggle : ParamWidget::Auto;
         }
      }

      std::vector<SliderSpec> slidersFromParams(ParamTable params, std::initializer_list<SliderUi> ui)
      {
         std::vector<SliderSpec> specs;
         specs.reserve(ui.size());
         for (const SliderUi& row : ui)
         {
            SliderSpec spec;
            spec.name = row.name;
            spec.label = row.label;
            spec.format = row.format;
            spec.choices = row.choices;
            spec.logarithmic = row.logarithmic;
            if (const ParamDescriptor* param = findParam(params, row.name))
            {
               spec.minValue = param->minValue;
               spec.maxValue = param->maxValue;
               spec.defaultValue = param->defaultValue;
               spec.widget = widgetFor(*param);
            }
            else
            {
               printf("SliderPanelModule: no parameter named '%s'\n", row.name);
            }
            specs.push_back(std::move(spec));
         }
         return specs;
      }

      namespace
      {
         SliderFormat formatFor(const ParamDescriptor& param)
         {
            switch (param.display)
            {
               case ParamDisplay::Percent:
                  return SliderFormat::Percent;
               case ParamDisplay::Decimal:
                  return SliderFormat::Decimal;
               case ParamDisplay::Integer:
                  return SliderFormat::Integer;
               case ParamDisplay::Decibels:
                  return SliderFormat::Decibels;
               case ParamDisplay::Hertz:
                  return SliderFormat::Hertz;
               case ParamDisplay::Millis:
                  return SliderFormat::Millis;
               case ParamDisplay::Ratio:
                  return SliderFormat::Ratio;
               case ParamDisplay::Choice:
                  return SliderFormat::Choice;
               case ParamDisplay::Pan:
                  return SliderFormat::Pan;
               case ParamDisplay::Auto:
               case ParamDisplay::Hidden:
                  break;
            }
            if (!param.choices.empty())
               return SliderFormat::Choice;
            if (param.kind != ParamKind::Float)
               return SliderFormat::Integer;
            return param.minValue == 0.0f && param.maxValue == 1.0f ? SliderFormat::Percent : SliderFormat::Decimal;
         }
      }

      std::vector<SliderSpec> slidersFromParams(ParamTable params)
      {
         std::vector<SliderSpec> specs;
         specs.reserve(params.size());
         for (const ParamDescriptor& param : params)
         {
            if (param.display == ParamDisplay::Hidden)
               continue;
            SliderSpec spec;
            spec.name = param.name;
            spec.label = param.displayLabel();
            spec.minValue = param.minValue;
            spec.maxValue = param.maxValue;
            spec.defaultValue = param.defaultValue;
            spec.format = formatFor(param);
            spec.choices.assign(param.choices.begin(), param.choices.end());
            spec.logarithmic = param.logarithmic && param.minValue > 0.0f;
            spec.widget = widgetFor(param);
            specs.push_back(std::move(spec));
         }
         return specs;
      }

      SliderPanelModule::SliderPanelModule(int id,
                                           const std::string& type,
                                           const std::string& name,
                                           ModuleCategory category,
                                           std::vector<SliderSpec> specs,
                                           float width,
                                           float headerHeight)
      : Module(id, type, name, category)
      , mSpecs(std::move(specs))
      , mHeaderHeight(headerHeight)
      {
         mValues.reserve(mSpecs.size());
         for (const auto& spec : mSpecs)
            mValues.push_back(spec.defaultValue);
         mWidth = width;
         layoutCells();
      }

      float SliderPanelModule::slidersTop() const
      {
         const size_t portRows = std::max(mInputs.size(), mOutputs.size());
         return kTitleBarHeight + 6.0f + static_cast<float>(portRows) * kPortStep + mHeaderHeight;
      }

      void SliderPanelModule::layoutCells()
      {
         mCells.clear();
         const float contentW = std::max(1.0f, mWidth - 2.0f * kSidePad);
         const auto widgetOf = [&](size_t row)
         {
            const SliderSpec& spec = mSpecs[row];
            if (spec.widget == ParamWidget::Auto)
               return spec.format == SliderFormat::Choice ? ParamWidget::Selector : ParamWidget::Slider;
            // An XY pad needs the next control for its other axis.
            if (spec.widget == ParamWidget::XY && row + 1 >= mSpecs.size())
               return ParamWidget::Slider;
            return spec.widget;
         };
         float y = slidersTop();
         size_t row = 0;
         while (row < mSpecs.size())
         {
            const ParamWidget widget = widgetOf(row);
            if (widget == ParamWidget::Knob)
            {
               // A run of knobs fills a grid, as many columns as fit.
               size_t end = row;
               while (end < mSpecs.size() && widgetOf(end) == ParamWidget::Knob)
                  ++end;
               const int count = static_cast<int>(end - row);
               const int columns = std::max(1, std::min(count, static_cast<int>(contentW / kKnobCellMinWidth)));
               const float cellW = contentW / static_cast<float>(columns);
               for (int i = 0; i < count; ++i)
               {
                  Cell cell;
                  cell.spec = static_cast<int>(row) + i;
                  cell.widget = ParamWidget::Knob;
                  cell.x = kSidePad + static_cast<float>(i % columns) * cellW;
                  cell.y = y + static_cast<float>(i / columns) * kKnobCellHeight;
                  cell.w = cellW;
                  cell.h = kKnobCellHeight;
                  mCells.push_back(cell);
               }
               y += static_cast<float>((count + columns - 1) / columns) * kKnobCellHeight + UITheme::kSpaceXs;
               row = end;
               continue;
            }
            Cell cell;
            cell.spec = static_cast<int>(row);
            cell.widget = widget;
            cell.x = kSidePad;
            cell.y = y;
            if (widget == ParamWidget::XY)
            {
               const float size = std::min(contentW, kXYPadMaxSize);
               cell.specY = static_cast<int>(row) + 1;
               cell.x = kSidePad + (contentW - size) * 0.5f;
               cell.w = size;
               cell.h = size;
               y += size + kXYCaptionHeight + UITheme::kSpaceSm;
               row += 2;
            }
            else
            {
               cell.w = contentW;
               cell.h = kRowHeight;
               y += kRowStep;
               row += 1;
            }
            mCells.push_back(cell);
         }
         setSize(mWidth, y + 4.0f);
      }

      const SliderPanelModule::Cell* SliderPanelModule::cellAt(float worldX, float worldY) const
      {
         const float localX = worldX - mX;
         const float localY = worldY - mY;
         for (const Cell& cell : mCells)
         {
            if (localX >= cell.x && localX <= cell.x + cell.w && localY >= cell.y && localY <= cell.y + cell.h)
               return &cell;
         }
         return nullptr;
      }

      const SliderPanelModule::Cell* SliderPanelModule::cellOf(int row) const
      {
         for (const Cell& cell : mCells)
         {
            if (cell.spec == row || cell.specY == row)
               return &cell;
         }
         return nullptr;
      }

      int SliderPanelModule::rowAt(float worldX, float worldY) const
      {
         const Cell* cell = cellAt(worldX, worldY);
         return cell ? cell->spec : -1;
      }

      std::string SliderPanelModule::controlNameAt(float worldX, float worldY) const
      {
         const int row = rowAt(worldX, worldY);
         return row >= 0 ? std::string(mSpecs[static_cast<size_t>(row)].name) : std::string();
      }

      bool SliderPanelModule::controlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         for (size_t row = 0; row < mSpecs.size(); ++row)
         {
            if (name != mSpecs[row].name)
               continue;
            const Cell* cell = cellOf(static_cast<int>(row));
            if (!cell)
               return false;
            x = mX + cell->x;
            y = mY + cell->y;
            w = cell->w;
            h = cell->h;
            return true;
         }
         return false;
      }

      bool SliderPanelModule::controlKnob(const std::string& name, float& cx, float& cy, float& radius) const
      {
         for (const Cell& cell : mCells)
         {
            if (cell.widget != ParamWidget::Knob || name != mSpecs[static_cast<size_t>(cell.spec)].name)
               continue;
            cx = mX + cell.x + cell.w * 0.5f;
            cy = mY + cell.y + UITheme::kSpaceXs + kKnobRadius;
            radius = kKnobRadius;
            return true;
         }
         return false;
      }

      bool SliderPanelModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         for (const auto& spec : mSpecs)
         {
            if (name != spec.name)
               continue;
            minValue = spec.minValue;
            maxValue = spec.maxValue;
            return true;
         }
         return false;
      }

      float SliderPanelModule::snap(int row, float value) const
      {
         const SliderSpec& spec = mSpecs[static_cast<size_t>(row)];
         value = std::max(spec.minValue, std::min(spec.maxValue, value));
         if (spec.format == SliderFormat::Integer || spec.format == SliderFormat::Choice)
            value = std::round(value);
         return value;
      }

      float SliderPanelModule::positionOf(int row, float value) const
      {
         const SliderSpec& spec = mSpecs[static_cast<size_t>(row)];
         const float range = spec.maxValue - spec.minValue;
         if (!(range > 0.0f))
            return 0.0f;
         float t = (value - spec.minValue) / range;
         if (spec.logarithmic && spec.minValue > 0.0f)
            t = std::log(std::max(value, spec.minValue) / spec.minValue) / std::log(spec.maxValue / spec.minValue);
         return std::max(0.0f, std::min(1.0f, t));
      }

      float SliderPanelModule::valueAt(int row, float position) const
      {
         const SliderSpec& spec = mSpecs[static_cast<size_t>(row)];
         const float t = std::max(0.0f, std::min(1.0f, position));
         return spec.logarithmic && spec.minValue > 0.0f ? spec.minValue * std::pow(spec.maxValue / spec.minValue, t)
                                                         : spec.minValue + t * (spec.maxValue - spec.minValue);
      }

      void SliderPanelModule::setFromPointer(int row, float worldX, float worldY)
      {
         const Cell* cell = cellOf(row);
         if (!cell)
            return;
         const float across = (worldX - mX - cell->x) / std::max(1.0f, cell->w);
         switch (cell->widget)
         {
            case ParamWidget::Knob:
               // Relative: up from where the drag began, the whole range in kKnobDragRange.
               mValues[static_cast<size_t>(row)] =
               snap(row, valueAt(row, mDragStartPosition + (mDragStartY - worldY) / kKnobDragRange));
               break;
            case ParamWidget::Toggle:
               break; // flipped by the click itself
            case ParamWidget::XY:
            {
               const float up = 1.0f - (worldY - mY - cell->y) / std::max(1.0f, cell->h);
               mValues[static_cast<size_t>(cell->spec)] = snap(cell->spec, valueAt(cell->spec, across));
               mValues[static_cast<size_t>(cell->specY)] = snap(cell->specY, valueAt(cell->specY, up));
               break;
            }
            case ParamWidget::Selector:
            {
               // Each whole value owns an equal part of the row.
               const SliderSpec& spec = mSpecs[static_cast<size_t>(row)];
               const float steps = std::floor(spec.maxValue - spec.minValue) + 1.0f;
               const float index = std::floor(std::max(0.0f, std::min(0.9999f, across)) * steps);
               mValues[static_cast<size_t>(row)] = snap(row, spec.minValue + index);
               break;
            }
            default:
               mValues[static_cast<size_t>(row)] = snap(row, valueAt(row, across));
               break;
         }
      }

      void SliderPanelModule::formatValue(int row, char* buf, size_t len) const
      {
         const SliderSpec& spec = mSpecs[static_cast<size_t>(row)];
         const float value = mValues[static_cast<size_t>(row)];
         switch (spec.format)
         {
            case SliderFormat::Percent:
               snprintf(buf, len, "%.0f%%", value * 100.0f);
               break;
            case SliderFormat::Decimal:
               snprintf(buf, len, "%.2f", value);
               break;
            case SliderFormat::Integer:
               snprintf(buf, len, "%d", static_cast<int>(std::lround(value)));
               break;
            case SliderFormat::Decibels:
               snprintf(buf, len, "%.1f dB", value);
               break;
            case SliderFormat::Hertz:
               formatFrequency(value, buf, len);
               break;
            case SliderFormat::Millis:
               snprintf(buf, len, "%.0f ms", value);
               break;
            case SliderFormat::Ratio:
               snprintf(buf, len, "%.1f:1", value);
               break;
            case SliderFormat::Pan:
            {
               const int amount = static_cast<int>(std::lround((value - 0.5f) * 200.0f));
               if (amount == 0)
                  snprintf(buf, len, "C");
               else
                  snprintf(buf, len, "%c%d", amount < 0 ? 'L' : 'R', std::abs(amount));
               break;
            }
            case SliderFormat::Choice:
            {
               const int index = static_cast<int>(std::lround(value));
               if (index >= 0 && index < static_cast<int>(spec.choices.size()))
                  snprintf(buf, len, "%s", spec.choices[static_cast<size_t>(index)]);
               else
                  snprintf(buf, len, "%d", index);
               break;
            }
         }
      }

      void SliderPanelModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         const float screenX = (mX + offsetX) * scale;
         const float screenY = (mY + offsetY) * scale;
         const float font = UITheme::kValueFontSize * scale;
         const float small = UITheme::kSmallFontSize * scale;
         WidgetPainter painter(renderer);
         char valueText[32];
         char line[64];

         // While it plays, a module with a cycle (an envelope's stages) shows where it is: a mark
         // moving along a hairline under the title bar.
         if (mLivePhase >= 0.0f)
         {
            const float stripY = screenY + (kTitleBarHeight + 2.5f) * scale;
            const float stripX = screenX + kSidePad * scale;
            const float stripW = (mWidth - 2.0f * kSidePad) * scale;
            renderer.strokeColor(UITheme::kSliderTrack);
            renderer.strokeWidth(std::max(1.0f, 1.5f * scale));
            renderer.line(stripX, stripY, stripX + stripW, stripY);
            renderer.fillColor(UITheme::kTextPrimary);
            renderer.circle(stripX + std::min(mLivePhase, 1.0f) * stripW, stripY, std::max(1.5f, 2.5f * scale));
            renderer.fill();
         }

         for (const Cell& cell : mCells)
         {
            const SliderSpec& spec = mSpecs[static_cast<size_t>(cell.spec)];
            const float x = screenX + cell.x * scale;
            const float y = screenY + cell.y * scale;
            const float w = cell.w * scale;
            const float h = cell.h * scale;
            const float t = positionOf(cell.spec, mValues[static_cast<size_t>(cell.spec)]);
            formatValue(cell.spec, valueText, sizeof(valueText));

            switch (cell.widget)
            {
               case ParamWidget::Knob:
               {
                  const float radius = kKnobRadius * scale;
                  const float cx = x + w * 0.5f;
                  const float cy = y + UITheme::kSpaceXs * scale + radius;
                  painter.drawKnob(cx, cy, radius, t, UITheme::kKnobBg, UITheme::kKnobFg);
                  renderer.fontSize(small);
                  const float labelY = y + (UITheme::kSpaceXs + 2.0f * kKnobRadius + 7.0f) * scale;
                  drawText(renderer, cx - renderer.textWidth(spec.label) * 0.5f, textBaselineCentered(labelY, small),
                           spec.label, UITheme::kTextPrimary, small);
                  drawText(renderer, cx - renderer.textWidth(valueText) * 0.5f,
                           textBaselineCentered(labelY + 10.0f * scale, small), valueText, UITheme::kTextSecondary, small);
                  break;
               }
               case ParamWidget::Toggle:
               {
                  const bool on = mValues[static_cast<size_t>(cell.spec)] >= 0.5f;
                  const float switchW = 26.0f * scale;
                  renderer.fillColor(on ? UITheme::kSliderFill : UITheme::kSliderTrack);
                  painter.drawToggle(x + w - switchW, y + 1.0f * scale, switchW, h - 2.0f * scale, on);
                  snprintf(line, sizeof(line), "%s %s", spec.label, valueText);
                  drawText(renderer, x + 4.0f * scale, textBaselineCentered(y + h * 0.5f, font), line,
                           UITheme::kTextPrimary, font);
                  break;
               }
               case ParamWidget::Selector:
               {
                  // The chosen segment is lit; ticks mark the others while they are wide enough to tell apart.
                  const float steps = std::floor(spec.maxValue - spec.minValue) + 1.0f;
                  const float index = std::round(mValues[static_cast<size_t>(cell.spec)] - spec.minValue);
                  const float segment = w / std::max(1.0f, steps);
                  renderer.fillColor(UITheme::kSliderTrack);
                  renderer.roundedRect(x, y, w, h, 3.0f * scale);
                  renderer.fill();
                  renderer.fillColor(UITheme::kSliderFill);
                  renderer.roundedRect(x + index * segment, y, segment, h, 3.0f * scale);
                  renderer.fill();
                  if (segment >= 6.0f * scale)
                  {
                     renderer.strokeColor(UITheme::kModuleBody);
                     renderer.strokeWidth(1.0f);
                     for (float step = 1.0f; step < steps; step += 1.0f)
                        renderer.line(x + step * segment, y + 2.0f * scale, x + step * segment, y + h - 2.0f * scale);
                  }
                  snprintf(line, sizeof(line), "%s %s", spec.label, valueText);
                  drawText(renderer, x + 4.0f * scale, textBaselineCentered(y + h * 0.5f, font), line,
                           UITheme::kTextPrimary, font);
                  break;
               }
               case ParamWidget::XY:
               {
                  const float up = positionOf(cell.specY, mValues[static_cast<size_t>(cell.specY)]);
                  // The dot stays inside the pad at both ends of each range.
                  const float inset = std::min(6.0f, w * 0.5f);
                  renderer.fillColor(UITheme::kSliderTrack);
                  painter.drawPanel(x, y, w, h, true);
                  renderer.fillColor(UITheme::kAccentCyan);
                  renderer.circle(x + inset + t * (w - 2.0f * inset), y + inset + (1.0f - up) * (h - 2.0f * inset), 5.0f * scale);
                  renderer.fill();
                  char upText[32];
                  formatValue(cell.specY, upText, sizeof(upText));
                  snprintf(line, sizeof(line), "%s %s / %s %s", spec.label, valueText,
                           mSpecs[static_cast<size_t>(cell.specY)].label, upText);
                  renderer.fontSize(small);
                  drawText(renderer, x + (w - renderer.textWidth(line)) * 0.5f,
                           textBaselineCentered(y + h + kXYCaptionHeight * 0.5f * scale, small), line, UITheme::kTextPrimary,
                           small);
                  break;
               }
               default:
                  painter.drawSlider(x, y, w, h, t, UITheme::kSliderTrack, UITheme::kSliderFill);
                  snprintf(line, sizeof(line), "%s %s", spec.label, valueText);
                  drawText(renderer, x + 4.0f * scale, textBaselineCentered(y + h * 0.5f, font), line,
                           UITheme::kTextPrimary, font);
                  break;
            }
         }
      }

      void SliderPanelModule::setControlValue(const std::string& name, float value)
      {
         for (size_t row = 0; row < mSpecs.size(); ++row)
         {
            if (name == mSpecs[row].name)
            {
               mValues[row] = snap(static_cast<int>(row), value);
               return;
            }
         }
      }

      float SliderPanelModule::getControlValue(const std::string& name) const
      {
         for (size_t row = 0; row < mSpecs.size(); ++row)
         {
            if (name == mSpecs[row].name)
               return mValues[row];
         }
         return 0.0f;
      }

      bool SliderPanelModule::handleMouseDown(float worldX, float worldY)
      {
         const Cell* cell = cellAt(worldX, worldY);
         if (!cell)
            return false;
         mDragRow = cell->spec;
         mDragStartY = worldY;
         mDragStartPosition = positionOf(cell->spec, mValues[static_cast<size_t>(cell->spec)]);
         if (cell->widget == ParamWidget::Toggle)
            mValues[static_cast<size_t>(cell->spec)] = mValues[static_cast<size_t>(cell->spec)] >= 0.5f ? 0.0f : 1.0f;
         else if (cell->widget != ParamWidget::Knob) // a knob waits for the drag: a click must not move it
            setFromPointer(cell->spec, worldX, worldY);
         return true;
      }

      bool SliderPanelModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         (void)dx;
         (void)dy;
         if (mDragRow < 0)
            return false;
         setFromPointer(mDragRow, worldX, worldY);
         return true;
      }

      void SliderPanelModule::handleMouseUp()
      {
         mDragRow = -1;
      }

   } // namespace wasm
} // namespace bespoke
