/**
 * BespokeSynth WASM - Canvas UI of the grid sequencers
 */

#include "BespokeWasm/modules/SequencerPanels.h"
#include "BespokeWasm/adapters/CircleSequencerModuleAdapter.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/NoteScheduling.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/adapters/EuclideanSequencerModuleAdapter.h"
#include "BespokeWasm/adapters/NoteLooperModuleAdapter.h"
#include "BespokeWasm/adapters/PlaySequencerModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kPi = 3.14159265358979f;
         constexpr int kRings = 4;
         constexpr float kRingPanelWidth = 180.0f;
         constexpr float kRingHeader = 168.0f;
         constexpr float kOuterRadius = 74.0f;
         constexpr float kRingSpacing = 16.0f;

         const Color kRingColors[kRings] = {
            UITheme::kAccentAmber, UITheme::kAccentCyan, UITheme::kAccentGreen, UITheme::kAccentMagenta
         };

         Color faded(const Color& color, float alpha)
         {
            return Color(color.r, color.g, color.b, alpha);
         }

         void fillRect(Renderer2D& renderer, float x, float y, float w, float h, const Color& color)
         {
            renderer.fillColor(color);
            renderer.rect(x, y, w, h);
            renderer.fill();
         }

         void fillDot(Renderer2D& renderer, float x, float y, float radius, const Color& color)
         {
            renderer.fillColor(color);
            renderer.beginPath();
            renderer.circle(x, y, radius);
            renderer.fill();
         }

         float ringRadius(int ring)
         {
            return kOuterRadius - static_cast<float>(ring) * kRingSpacing;
         }

         /** Dot size that keeps neighbouring steps apart. */
         float dotRadius(int ring, int steps)
         {
            const float spacing = 2.0f * kPi * ringRadius(ring) / static_cast<float>(std::max(1, steps));
            return std::max(1.5f, std::min(5.0f, spacing * 0.42f));
         }
      }

      // --- GridPanelModule ---

      GridPanelModule::GridPanelModule(int id, const WasmModuleAdapter& adapter, float width, float headerHeight)
      : SliderPanelModule(id, adapter.typeId(), adapter.displayName(), adapter.category(),
                          slidersFromParams(adapter.paramTable()), width, headerHeight)
      {
         for (const ParamDescriptor& param : adapter.paramTable())
         {
            if (param.display == ParamDisplay::Hidden)
               mHidden[param.name] = param.defaultValue;
         }
      }

      void GridPanelModule::setControlValue(const std::string& name, float value)
      {
         const auto it = mHidden.find(name);
         if (it == mHidden.end())
            SliderPanelModule::setControlValue(name, value);
         else
            it->second = std::max(0.0f, std::round(value));
      }

      float GridPanelModule::getControlValue(const std::string& name) const
      {
         const auto it = mHidden.find(name);
         return it == mHidden.end() ? SliderPanelModule::getControlValue(name) : it->second;
      }

      bool GridPanelModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         if (mHidden.count(name) == 0)
            return SliderPanelModule::controlRange(name, minValue, maxValue);
         minValue = 0.0f;
         maxValue = 65535.0f;
         return true;
      }

      int GridPanelModule::intValue(const std::string& name) const
      {
         return static_cast<int>(std::lround(getControlValue(name)));
      }

      bool GridPanelModule::bit(const std::string& prefix, int step) const
      {
         const std::string word = prefix + static_cast<char>('a' + step / 16);
         return (intValue(word) & (1 << (step % 16))) != 0;
      }

      void GridPanelModule::setBit(const std::string& prefix, int step, bool on)
      {
         const std::string word = prefix + static_cast<char>('a' + step / 16);
         const int mask = intValue(word);
         const int flag = 1 << (step % 16);
         setControlValue(word, static_cast<float>(on ? (mask | flag) : (mask & ~flag)));
      }

      void GridPanelModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         SliderPanelModule::render(renderer, offsetX, offsetY, scale);
         renderHeader(renderer, (mX + offsetX + kSidePad) * scale, (mY + offsetY + headerTop()) * scale, scale);
      }

      bool GridPanelModule::handleMouseDown(float worldX, float worldY)
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x < headerWidth() && y >= 0.0f && y < mHeaderHeight && pressHeader(x, y))
         {
            mPainting = true;
            return true;
         }
         return SliderPanelModule::handleMouseDown(worldX, worldY);
      }

      bool GridPanelModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         if (!mPainting)
            return SliderPanelModule::handleMouseDrag(worldX, worldY, dx, dy);
         dragHeader(worldX - mX - kSidePad, worldY - mY - headerTop());
         return true;
      }

      void GridPanelModule::handleMouseUp()
      {
         mPainting = false;
         SliderPanelModule::handleMouseUp();
      }

      // --- StepRowsModule ---

      StepRowsModule::StepRowsModule(int id, const WasmModuleAdapter& adapter, const char* prefix, int rows,
                                     float rowHeight, float labelWidth, float width)
      : GridPanelModule(id, adapter, width, static_cast<float>(rows) * rowHeight + 6.0f)
      , mPrefix(prefix)
      , mRows(rows)
      , mRowHeight(rowHeight)
      , mLabelWidth(labelWidth)
      {
      }

      bool StepRowsModule::cellAt(float x, float y, int& row, int& step) const
      {
         row = static_cast<int>(std::floor(y / mRowHeight));
         const float gridWidth = headerWidth() - mLabelWidth;
         const float inGrid = x - mLabelWidth;
         if (row < 0 || row >= mRows || inGrid < 0.0f || inGrid >= gridWidth)
            return false;
         const int count = columns(row);
         step = std::min(count - 1, static_cast<int>(inGrid / gridWidth * static_cast<float>(count)));
         return true;
      }

      bool StepRowsModule::pressHeader(float x, float y)
      {
         int row = 0;
         int step = 0;
         if (cellAt(x, y, row, step))
         {
            mPaintOn = !cellShown(row, step);
            setBit(mPrefix + std::to_string(row), step, mPaintOn);
            return true;
         }
         row = static_cast<int>(std::floor(y / mRowHeight));
         if (x < mLabelWidth && row >= 0 && row < mRows)
         {
            pressLabel(row);
            return true;
         }
         return false;
      }

      void StepRowsModule::dragHeader(float x, float y)
      {
         int row = 0;
         int step = 0;
         if (cellAt(x, y, row, step))
            setBit(mPrefix + std::to_string(row), step, mPaintOn);
      }

      bool StepRowsModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         // "<prefix><row><word>": the word's letter picks sixteen steps of the row.
         if (name.size() < mPrefix.size() + 2 || name.compare(0, mPrefix.size(), mPrefix) != 0)
            return false;
         int row = 0;
         for (size_t i = mPrefix.size(); i + 1 < name.size(); ++i)
         {
            if (name[i] < '0' || name[i] > '9')
               return false;
            row = row * 10 + (name[i] - '0');
         }
         const int word = name.back() - 'a';
         if (row >= mRows || word < 0 || word * 16 >= columns(row))
            return false;
         const int count = columns(row);
         const float cell = (headerWidth() - mLabelWidth) / static_cast<float>(count);
         x = kSidePad + mLabelWidth + static_cast<float>(word * 16) * cell;
         y = headerTop() + static_cast<float>(row) * mRowHeight;
         w = static_cast<float>(std::min(16, count - word * 16)) * cell;
         h = mRowHeight - 1.0f;
         return true;
      }

      std::string StepRowsModule::controlNameAt(float worldX, float worldY) const
      {
         int row = 0;
         int step = 0;
         if (cellAt(worldX - mX - kSidePad, worldY - mY - headerTop(), row, step))
            return mPrefix + std::to_string(row) + static_cast<char>('a' + step / 16);
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      void StepRowsModule::renderLabel(Renderer2D& renderer, int row, float x, float y, float w, float h)
      {
         (void)renderer;
         (void)row;
         (void)x;
         (void)y;
         (void)w;
         (void)h;
      }

      void StepRowsModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float gridWidth = (headerWidth() - mLabelWidth) * scale;
         const float left = originX + mLabelWidth * scale;
         for (int row = 0; row < mRows; ++row)
         {
            const float y = originY + static_cast<float>(row) * mRowHeight * scale;
            const float h = (mRowHeight - 1.0f) * scale;
            if (mLabelWidth > 0.0f)
               renderLabel(renderer, row, originX, y, (mLabelWidth - 2.0f) * scale, h);
            const int count = columns(row);
            const float cell = gridWidth / static_cast<float>(count);
            const float gap = std::min(1.0f * scale, cell * 0.2f);
            for (int step = 0; step < count; ++step)
            {
               const float x = left + static_cast<float>(step) * cell;
               const float shade = step % 4 == 0 ? 0.2f : 0.14f;
               const Color color = cellShown(row, step) ? faded(kRingColors[row % kRings], 0.95f)
                                                        : Color(shade, shade, shade + 0.02f, 1.0f);
               fillRect(renderer, x, y, cell - gap, h, color);
            }
         }
      }

      // --- Polyrhythms ---

      PolyrhythmsModule::PolyrhythmsModule(int id, const WasmModuleAdapter& adapter)
      : StepRowsModule(id, adapter, "row", 8, 12.0f, 0.0f, 260.0f)
      {
      }

      Module::StepRow GridPanelModule::maskRow(std::string label, const std::string& prefix, int steps)
      {
         StepRow row{ std::move(label), steps, {} };
         for (int word = 0; word * 16 < steps; ++word)
            row.words.push_back(prefix + static_cast<char>('a' + word));
         return row;
      }

      std::vector<Module::StepRow> StepRowsModule::stepRows() const
      {
         const std::string kind = mPrefix == "lane" ? "Lane " : "Row ";
         std::vector<StepRow> rows;
         for (int row = 0; row < mRows; ++row)
            rows.push_back(maskRow(kind + std::to_string(row + 1), mPrefix + std::to_string(row), columns(row)));
         return rows;
      }

      std::vector<Module::StepRow> PlaySequencerModule::stepRows() const
      {
         auto rows = StepRowsModule::stepRows();
         rows.push_back({ "Muted lanes", mRows, { "mutes" }, "lane" });
         return rows;
      }

      std::vector<Module::StepRow> CircleSequencerModule::stepRows() const
      {
         std::vector<StepRow> rows;
         for (int ring = 0; ring < kCircleRings; ++ring)
            rows.push_back(maskRow("Ring " + std::to_string(ring + 1), "ring" + std::to_string(ring), ringLength(ring)));
         return rows;
      }

      int PolyrhythmsModule::columns(int row) const
      {
         return std::max(1, std::min(36, intValue("length" + std::to_string(row))));
      }

      // --- Play sequencer ---

      PlaySequencerModule::PlaySequencerModule(int id, const WasmModuleAdapter& adapter)
      : StepRowsModule(id, adapter, "lane", kPlaySequencerLanes, 9.0f, 12.0f, 290.0f)
      {
      }

      int PlaySequencerModule::columns(int row) const
      {
         (void)row;
         PlaySequencerParams params;
         params.interval = intValue("interval");
         params.measures = intValue("measures");
         return PlaySequencerModuleAdapter::stepCount(params);
      }

      std::string PlaySequencerModule::controlNameAt(float worldX, float worldY) const
      {
         // The column left of the grid switches lanes off.
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x < mLabelWidth && y >= 0.0f && y < static_cast<float>(mRows) * mRowHeight)
            return "mutes";
         return StepRowsModule::controlNameAt(worldX, worldY);
      }

      bool PlaySequencerModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         if (name != "mutes")
            return StepRowsModule::headerControlRect(name, x, y, w, h);
         x = kSidePad;
         y = headerTop();
         w = mLabelWidth;
         h = static_cast<float>(mRows) * mRowHeight;
         return true;
      }

      void PlaySequencerModule::pressLabel(int row)
      {
         setControlValue("mutes", static_cast<float>(intValue("mutes") ^ (1 << row)));
      }

      void PlaySequencerModule::renderLabel(Renderer2D& renderer, int row, float x, float y, float w, float h)
      {
         const bool muted = (intValue("mutes") & (1 << row)) != 0;
         fillRect(renderer, x, y, w, h, muted ? Color(0.7f, 0.2f, 0.2f, 1.0f) : Color(0.3f, 0.3f, 0.33f, 1.0f));
      }

      bool PlaySequencerModule::absorbTap(const ModuleTap& tap)
      {
         bool changed = false;
         for (int lane = 0; lane < kPlaySequencerLanes; ++lane)
         {
            const std::string prefix = mPrefix + std::to_string(lane);
            for (int step = 0; step < kPlaySequencerMaxSteps; ++step)
            {
               const int flag = 1 << (step % 8);
               const bool written = (tap.data[lane * 8 + step / 8] & flag) != 0;
               const bool erased = (tap.data[(kPlaySequencerLanes + lane) * 8 + step / 8] & flag) != 0;
               if ((written && !bit(prefix, step)) || (erased && bit(prefix, step)))
               {
                  setBit(prefix, step, written);
                  changed = true;
               }
            }
         }
         return changed;
      }

      // --- Circle sequencer ---

      CircleSequencerModule::CircleSequencerModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, kRingPanelWidth, kRingHeader)
      {
      }

      int CircleSequencerModule::ringLength(int ring) const
      {
         return std::max(1, std::min(32, intValue("length" + std::to_string(ring))));
      }

      bool CircleSequencerModule::cellAt(float x, float y, int& ring, int& step) const
      {
         const float dx = x - headerWidth() * 0.5f;
         const float dy = y - kRingHeader * 0.5f;
         const float distance = std::sqrt(dx * dx + dy * dy);
         ring = static_cast<int>(std::lround((kOuterRadius - distance) / kRingSpacing));
         if (ring < 0 || ring >= kRings || std::fabs(distance - ringRadius(ring)) > kRingSpacing * 0.5f)
            return false;
         const int length = ringLength(ring);
         // Clockwise from the top.
         const float turn = std::atan2(dx, -dy) / (2.0f * kPi);
         const int position = wrapStep(std::lround(turn * static_cast<float>(length)), length);
         step = wrapStep(position + intValue("rotation" + std::to_string(ring)), length);
         return true;
      }

      bool CircleSequencerModule::pressHeader(float x, float y)
      {
         int ring = 0;
         int step = 0;
         if (!cellAt(x, y, ring, step))
            return false;
         const std::string prefix = "ring" + std::to_string(ring);
         mPaintOn = !bit(prefix, step);
         setBit(prefix, step, mPaintOn);
         return true;
      }

      void CircleSequencerModule::dragHeader(float x, float y)
      {
         int ring = 0;
         int step = 0;
         if (cellAt(x, y, ring, step))
            setBit("ring" + std::to_string(ring), step, mPaintOn);
      }

      bool CircleSequencerModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         // "ring<N><word>"
         if (name.size() != 6 || name.compare(0, 4, "ring") != 0)
            return false;
         const int ring = name[4] - '0';
         const int word = name[5] - 'a';
         if (ring < 0 || ring >= kRings || word < 0 || word * 16 >= ringLength(ring))
            return false;
         const float reach = ringRadius(ring) + kRingSpacing * 0.5f;
         x = kSidePad + headerWidth() * 0.5f - reach;
         y = headerTop() + kRingHeader * 0.5f - reach;
         w = 2.0f * reach;
         h = 2.0f * reach;
         return true;
      }

      std::string CircleSequencerModule::controlNameAt(float worldX, float worldY) const
      {
         int ring = 0;
         int step = 0;
         if (cellAt(worldX - mX - kSidePad, worldY - mY - headerTop(), ring, step))
            return "ring" + std::to_string(ring) + static_cast<char>('a' + step / 16);
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      void CircleSequencerModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float cx = originX + headerWidth() * 0.5f * scale;
         const float cy = originY + kRingHeader * 0.5f * scale;
         for (int ring = 0; ring < kRings; ++ring)
         {
            const int length = ringLength(ring);
            const int rotation = intValue("rotation" + std::to_string(ring));
            const std::string prefix = "ring" + std::to_string(ring);
            for (int position = 0; position < length; ++position)
            {
               const float angle = 2.0f * kPi * static_cast<float>(position) / static_cast<float>(length);
               const float x = cx + std::sin(angle) * ringRadius(ring) * scale;
               const float y = cy - std::cos(angle) * ringRadius(ring) * scale;
               const bool on = bit(prefix, wrapStep(position + rotation, length));
               fillDot(renderer, x, y, dotRadius(ring, length) * scale,
                       on ? kRingColors[ring] : faded(kRingColors[ring], 0.2f));
            }
         }
      }

      // --- Euclidean sequencer ---

      EuclideanSequencerModule::EuclideanSequencerModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, kRingPanelWidth, kRingHeader)
      {
      }

      void EuclideanSequencerModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float cx = originX + headerWidth() * 0.5f * scale;
         const float cy = originY + kRingHeader * 0.5f * scale;
         for (int ring = 0; ring < kRings; ++ring)
         {
            const std::string index = std::to_string(ring);
            const int steps = std::max(0, std::min(kEuclideanMaxSteps, intValue("steps" + index)));
            const int onsets = intValue("onsets" + index);
            const int rotation = intValue("rotation" + index);
            for (int step = 0; step < steps; ++step)
            {
               const float angle = 2.0f * kPi * static_cast<float>(step) / static_cast<float>(steps);
               const float x = cx + std::sin(angle) * ringRadius(ring) * scale;
               const float y = cy - std::cos(angle) * ringRadius(ring) * scale;
               const bool hit = EuclideanSequencerModuleAdapter::isHit(steps, onsets, rotation, step);
               fillDot(renderer, x, y, dotRadius(ring, steps) * (hit ? 1.0f : 0.6f) * scale,
                       hit ? kRingColors[ring] : faded(kRingColors[ring], 0.3f));
            }
         }
      }

      // --- Note looper ---

      namespace
      {
         constexpr float kRollHeight = 72.0f;
         constexpr float kButtonTop = kRollHeight + 3.0f;
         constexpr float kButtonHeight = 13.0f;
      }

      NoteLooperModule::NoteLooperModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, 220.0f, kButtonTop + kButtonHeight + 5.0f)
      {
      }

      bool NoteLooperModule::absorbTap(const ModuleTap& tap)
      {
         // No bar count: a stopped transport's empty tap. The loop is still there, so keep showing it.
         if (tap.data[2] != 0)
            std::memcpy(mRoll, tap.data, sizeof(mRoll));
         return false;
      }

      std::string NoteLooperModule::controlNameAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x < headerWidth() && y >= kButtonTop && y < kButtonTop + kButtonHeight)
            return "clear";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

      bool NoteLooperModule::headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
      {
         if (name != "clear")
            return false;
         x = kSidePad;
         y = headerTop() + kButtonTop;
         w = headerWidth();
         h = kButtonHeight;
         return true;
      }

      bool NoteLooperModule::pressHeader(float x, float y)
      {
         (void)x;
         if (y < kButtonTop || y >= kButtonTop + kButtonHeight)
            return false;
         setControlValue("clear", getControlValue("clear") + 1.0f);
         mRoll[0] = 0;
         return true;
      }

      void NoteLooperModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float width = headerWidth() * scale;
         const float height = kRollHeight * scale;
         fillRect(renderer, originX, originY, width, height, Color(0.08f, 0.08f, 0.1f, 1.0f));

         const int count = std::min<int>(mRoll[0], kNoteLooperShownEvents);
         int low = 127;
         int high = 0;
         for (int i = 0; i < count; ++i)
         {
            low = std::min<int>(low, mRoll[4 + 4 * i]);
            high = std::max<int>(high, mRoll[4 + 4 * i]);
         }
         // At least two octaves, so one note is not a solid block.
         const int span = std::max(24, high - low + 1);
         const float rowHeight = height / static_cast<float>(span);
         const int bars = std::max(1, intValue("bars"));
         for (int bar = 1; bar < bars; ++bar)
            fillRect(renderer, originX + width * static_cast<float>(bar) / static_cast<float>(bars), originY,
                     1.0f * scale, height, Color(0.25f, 0.25f, 0.28f, 1.0f));
         for (int i = 0; i < count; ++i)
         {
            const uint8_t* note = mRoll + 4 + 4 * i;
            const float start = static_cast<float>(note[2]) / 255.0f;
            const float length = std::max(0.01f, static_cast<float>(note[3]) / 255.0f);
            const float y = originY + height - static_cast<float>(note[0] - low + 1) * rowHeight;
            const Color color = faded(UITheme::kAccentAmber, 0.35f + 0.65f * static_cast<float>(note[1]) / 127.0f);
            const float first = std::min(length, 1.0f - start);
            fillRect(renderer, originX + start * width, y, first * width, std::max(1.5f * scale, rowHeight), color);
            if (length > first) // wraps past the loop's end
               fillRect(renderer, originX, y, (length - first) * width, std::max(1.5f * scale, rowHeight), color);
         }
         fillRect(renderer, originX + static_cast<float>(mRoll[1]) / 255.0f * width, originY, 1.0f * scale, height,
                  UITheme::kAccentCyan);

         const float buttonY = originY + kButtonTop * scale;
         fillRect(renderer, originX, buttonY, width, kButtonHeight * scale, Color(0.2f, 0.2f, 0.23f, 1.0f));
         const float font = UITheme::kValueFontSize * scale;
         drawText(renderer, originX + 4.0f * scale, textBaselineCentered(buttonY + kButtonHeight * 0.5f * scale, font),
                  "Clear loop", UITheme::kTextPrimary, font);
      }

   } // namespace wasm
} // namespace bespoke
