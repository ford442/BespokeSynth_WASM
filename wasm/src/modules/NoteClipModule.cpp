/**
 * BespokeSynth WASM - Canvas UI of the note clip player
 */

#include "BespokeWasm/modules/NoteClipModule.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kPanelWidth = 220.0f;
         constexpr float kRollHeight = 76.0f;
         constexpr float kStatusHeight = 18.0f; // the count of notes, and the button beside it
         constexpr float kEditWidth = 58.0f;
         constexpr float kHeaderGap = 5.0f;
         /** The roll is drawn on this grid, so a clip of any size is a bounded number of boxes. */
         constexpr int kColumns = 200;
         constexpr int kGapColumns = 3; // the narrowest box with a gap behind it
         constexpr int kMaxRows = 38;
         /** At least two octaves, so one note is not a solid block. */
         constexpr int kMinPitches = 24;

         Color faded(const Color& color, float alpha)
         {
            return Color(color.r, color.g, color.b, color.a * alpha);
         }

         void fillRect(Renderer2D& renderer, float x, float y, float w, float h, const Color& color)
         {
            renderer.fillColor(color);
            renderer.rect(x, y, w, h);
            renderer.fill();
         }
      }

      NoteClipModule::NoteClipModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, kPanelWidth, kRollHeight + kStatusHeight + kHeaderGap)
      , mClip(makeNoteClip({}))
      {
      }

      void NoteClipModule::setNoteClip(std::shared_ptr<const NoteClip> clip)
      {
         mClip = clip ? std::move(clip) : makeNoteClip({});
      }

      void NoteClipModule::setStringProperty(const std::string& name, const std::string& value)
      {
         NoteClip clip;
         if (name == kNoteClipProperty && noteClipFromText(value, clip))
            setNoteClip(makeNoteClip(std::move(clip)));
      }

      std::string NoteClipModule::getStringProperty(const std::string& name) const
      {
         if (name != kNoteClipProperty)
            return {};
         if (mTextRevision != mClip->revision)
         {
            mText = noteClipToText(*mClip);
            mTextRevision = mClip->revision;
         }
         return mText;
      }

      bool NoteClipModule::absorbTap(const ModuleTap& tap)
      {
         std::memcpy(&mLive, tap.data, sizeof(mLive));
         return false;
      }

      ClipRegion NoteClipModule::region() const
      {
         NoteClipParams params;
         params.start = getControlValue("start");
         params.length = getControlValue("length");
         return NoteClipModuleAdapter::regionOf(params, mClip.get());
      }

      double NoteClipModule::playhead() const
      {
         const bool runs = mLive.recording != 0 || mLive.phase == NoteClipTap::Playing || mLive.phase == NoteClipTap::Ending;
         return runs ? static_cast<double>(mLive.position) : -1.0;
      }

      bool NoteClipModule::editButtonAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         return !isMinimized() && x >= headerWidth() - kEditWidth && x < headerWidth() && y >= kRollHeight &&
                y < kRollHeight + kStatusHeight;
      }

      double NoteClipModule::shownBeats() const
      {
         const ClipRegion part = region();
         return std::max(mClip->length, part.start + part.length);
      }

      double NoteClipModule::beatAt(float x) const
      {
         const double shown = shownBeats();
         const double snap = shown > 64.0 ? kBeatsPerMeasure : (shown > 4.0 ? 1.0 : 0.25);
         const double beat = shown * std::clamp(static_cast<double>(x / headerWidth()), 0.0, 1.0);
         return std::round(beat / snap) * snap;
      }

      bool NoteClipModule::pressHeader(float x, float y)
      {
         if (y >= kRollHeight)
            return false;
         // A click plays all of the clip; the drag that may follow chooses a part.
         setControlValue("start", 0.0f);
         setControlValue("length", 0.0f);
         mDragFrom = beatAt(x);
         return true;
      }

      void NoteClipModule::dragHeader(float x, float y)
      {
         (void)y;
         const double to = std::min(beatAt(x), mClip->length);
         const double from = std::min(mDragFrom, mClip->length);
         const bool part = to != from;
         setControlValue("start", part ? static_cast<float>(std::min(from, to)) : 0.0f);
         setControlValue("length", part ? static_cast<float>(std::fabs(to - from)) : 0.0f);
      }

      void NoteClipModule::layOutNotes()
      {
         const double shown = shownBeats();
         if (mBarsRevision == mClip->revision && mBarsBeats == shown)
            return;
         mBarsRevision = mClip->revision;
         mBarsBeats = shown;
         mBars.clear();

         int low = 127;
         int high = 0;
         for (const ClipNote& note : mClip->notes)
         {
            low = std::min<int>(low, note.pitch);
            high = std::max<int>(high, note.pitch);
         }
         if (mClip->notes.empty())
            low = high = 60;
         const int pitches = std::max(kMinPitches, high - low + 1);
         low = std::max(0, std::min(low, 127 - pitches + 1));
         mRows = std::min(pitches, kMaxRows);

         // The velocity in each cell. A note wide enough to show a gap has a box of its own; shorter
         // ones that touch share one, or a long clip would be a box for nearly every cell.
         enum class Cell : uint8_t
         {
            Inside,
            ShortNote,
            LongNote
         };
         std::vector<float> cells(static_cast<size_t>(mRows * kColumns), 0.0f);
         std::vector<Cell> starts(cells.size(), Cell::Inside);
         const double perBeat = static_cast<double>(kColumns) / shown;
         for (const ClipNote& note : mClip->notes)
         {
            const int row = mRows - 1 - (note.pitch - low) * mRows / pitches;
            const int from = static_cast<int>(note.start * perBeat);
            if (from >= kColumns)
               break; // sorted: nothing further is in view
            const int to = std::clamp(static_cast<int>(std::ceil(note.end() * perBeat)), from + 1, kColumns);
            Cell& start = starts[static_cast<size_t>(row * kColumns + from)];
            start = std::max(start, to - from >= kGapColumns ? Cell::LongNote : Cell::ShortNote);
            for (int column = from; column < to; ++column)
            {
               float& cell = cells[static_cast<size_t>(row * kColumns + column)];
               cell = std::max(cell, note.velocity);
            }
         }
         for (int row = 0; row < mRows; ++row)
         {
            bool shortRun = false; // the last box holds short notes only
            for (int column = 0; column < kColumns; ++column)
            {
               const size_t at = static_cast<size_t>(row * kColumns + column);
               if (cells[at] <= 0.0f)
                  continue;
               const bool apart = column == 0 || cells[at - 1] <= 0.0f;
               if (apart || starts[at] == Cell::LongNote || (starts[at] == Cell::ShortNote && !shortRun))
               {
                  mBars.push_back({ row, column, column + 1, cells[at] });
                  shortRun = starts[at] == Cell::ShortNote;
                  continue;
               }
               mBars.back().to = column + 1;
               if (shortRun)
                  mBars.back().velocity = std::max(mBars.back().velocity, cells[at]);
            }
         }
      }

      void NoteClipModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         layOutNotes();
         const float width = headerWidth() * scale;
         const float height = kRollHeight * scale;
         const double shown = mBarsBeats;
         const auto xOf = [&](double beat)
         {
            return originX + width * static_cast<float>(std::clamp(beat / shown, 0.0, 1.0));
         };

         fillRect(renderer, originX, originY, width, height, UITheme::kBgDark);
         const ClipRegion part = region();
         const float partFrom = xOf(part.start);
         const float partTo = xOf(part.start + part.length);
         fillRect(renderer, partFrom, originY, partTo - partFrom, height, UITheme::kBgElevated);

         // Bar lines, thinned out so they stay apart in a long clip.
         double every = kBeatsPerMeasure;
         while (shown / every > 32.0)
            every *= 2.0;
         for (double beat = every; beat < shown; beat += every)
            fillRect(renderer, xOf(beat), originY, 1.0f * scale, height, UITheme::kBgTrack);

         const float columnWidth = width / static_cast<float>(kColumns);
         const float rowHeight = height / static_cast<float>(mRows);
         for (const Bar& bar : mBars)
         {
            const float x = originX + static_cast<float>(bar.from) * columnWidth;
            // A hairline between two notes in a row at one pitch, where there is room for it.
            const float w = static_cast<float>(bar.to - bar.from) * columnWidth;
            const float gap = bar.to - bar.from >= kGapColumns ? 0.5f * scale : 0.0f;
            const bool plays = x + w > partFrom && x < partTo;
            const float strength = 0.35f + 0.65f * bar.velocity;
            fillRect(renderer, x, originY + static_cast<float>(bar.row) * rowHeight, w - gap, rowHeight,
                     faded(plays ? UITheme::kAccentAmber : UITheme::kTextSecondary, plays ? strength : 0.5f * strength));
         }
         const bool recording = isRecording();
         if (playhead() >= 0.0)
            fillRect(renderer, xOf(playhead()), originY, 1.0f * scale, height, recording ? UITheme::kRecord : UITheme::kAccentCyan);

         char status[96];
         const bool armed = getControlValue("record") != 0.0f;
         const char* phase = recording                                ? "Recording"
                             : armed                                  ? "Armed"
                               : mLive.phase == NoteClipTap::Waiting  ? "Waiting"
                                 : mLive.phase == NoteClipTap::Ending ? "Ending"
                                                                      : "";
         const int count = static_cast<int>(mClip->notes.size());
         if (count == 0)
            std::snprintf(status, sizeof(status), "Empty clip%s%s", *phase ? " - " : "", phase);
         else
            std::snprintf(status, sizeof(status), "%d note%s, %g beats%s%s", count, count == 1 ? "" : "s", mClip->length,
                          *phase ? " - " : "", phase);
         const float font = UITheme::kSmallFontSize * scale;
         const float baseline = textBaselineCentered(originY + height + 0.5f * kStatusHeight * scale, font);
         const float buttonX = originX + width - kEditWidth * scale;
         char shownStatus[96];
         renderer.fontSize(font);
         truncateWithEllipsis(renderer, status, buttonX - originX - 4.0f * scale, shownStatus, sizeof(shownStatus));
         drawText(renderer, originX, baseline, shownStatus, recording || armed ? UITheme::kRecord : UITheme::kTextSecondary, font);

         renderer.fillColor(UITheme::kBgTrack);
         renderer.roundedRect(buttonX, originY + height + 2.0f * scale, kEditWidth * scale, (kStatusHeight - 2.0f) * scale, 3.0f * scale);
         renderer.fill();
         const char* const label = "Edit notes";
         drawText(renderer, buttonX + 0.5f * (kEditWidth * scale - renderer.textWidth(label)), baseline + 1.0f * scale, label,
                  UITheme::kTextPrimary, font);
      }

   } // namespace wasm
} // namespace bespoke
