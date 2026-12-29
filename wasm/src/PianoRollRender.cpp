/**
 * BespokeSynth WASM - Piano roll: drawing
 *
 * Only what is in view is drawn. Notes are sorted by start, so the first one that can reach the view
 * is found by search, and a note whose pixels are all taken by earlier ones of its row is left out:
 * a zoomed-out clip costs what its rows are wide, not what it holds.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/PianoRoll.h"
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
         constexpr float kLabelRow = 11.0f; // the least row height with room for text
         constexpr float kLabelWidth = 26.0f;
         constexpr float kStemWidth = 4.0f;
         constexpr int kGhostNotes = 3000; // drawn at most, over all other clips
         constexpr bool kBlackKey[12] = { false, true, false, true, false, false, true, false, true, false, true, false };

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

         void strokeRect(Renderer2D& renderer, const PianoRoll::Rect& rect, const Color& color)
         {
            renderer.strokeColor(color);
            renderer.strokeWidth(1.0f);
            renderer.rect(rect.x + 0.5f, rect.y + 0.5f, std::max(1.0f, rect.w - 1.0f), std::max(1.0f, rect.h - 1.0f));
            renderer.stroke();
         }

         void clipTo(Renderer2D& renderer, const PianoRoll::Rect& rect)
         {
            renderer.scissor(rect.x, rect.y, rect.w, rect.h);
         }
      }

      void PianoRoll::renderHeader(Renderer2D& renderer) const
      {
         const Rect& header = mLayout.header;
         fillRect(renderer, header.x, header.y, header.w, header.h, UITheme::kToolbarBg);
         fillRect(renderer, header.x, header.y, header.w, 2.0f, mFocused ? UITheme::kSelection : UITheme::kToolbarBorder);

         const float font = UITheme::kLabelFontSize;
         const float centre = header.y + 0.5f * header.h;
         const char* const labels[] = { "Draw", "Select", nullptr, mScene.scaleName.empty() ? "No scale" : mScene.scaleName.c_str(), "Edit", "View", "" };
         const std::string snapLabel = std::string("Snap ") + kBeatSnaps[mSnap].label;
         float titleEnd = header.w;
         for (size_t i = 0; i < mLayout.buttons.size(); ++i)
         {
            const Rect& hit = mLayout.buttons[i];
            if (hit.w <= 0.0f)
               continue;
            titleEnd = std::min(titleEnd, hit.x);
            const auto button = static_cast<Button>(i);
            const bool on = (button == Button::Draw && mTool == Tool::Draw) || (button == Button::Select && mTool == Tool::Select) ||
                            (button == Button::Scale && mShowScale && mScene.scalePitches != 0) ||
                            (button == Button::Snap && mMenu == Menu::Snap) || (button == Button::Edit && mMenu == Menu::Edit) ||
                            (button == Button::View && mMenu == Menu::View);
            const Rect box = { hit.x, hit.y + 9.0f, hit.w, hit.h - 18.0f };
            if (button == Button::Close)
            {
               const float x = box.x + 0.5f * box.w;
               renderer.strokeColor(UITheme::kTextPrimary);
               renderer.strokeWidth(1.5f);
               renderer.line(x - 5.0f, centre - 5.0f, x + 5.0f, centre + 5.0f);
               renderer.line(x - 5.0f, centre + 5.0f, x + 5.0f, centre - 5.0f);
               continue;
            }
            const Color fill = on ? UITheme::kSelection : UITheme::kBgTrack;
            renderer.fillColor(fill);
            renderer.roundedRect(box.x, box.y, box.w, box.h, 3.0f);
            renderer.fill();
            const char* label = button == Button::Snap ? snapLabel.c_str() : labels[i];
            renderer.fontSize(font);
            const float width = renderer.textWidth(label);
            drawText(renderer, box.x + std::max(4.0f, 0.5f * (box.w - width)), textBaselineCentered(centre, font), label,
                     on ? readableTextOn(fill) : UITheme::kTextPrimary, font);
         }

         const float left = header.x + UITheme::kSpaceLg;
         const float room = titleEnd - left - UITheme::kSpaceLg;
         if (room < 30.0f)
            return;
         char title[128];
         renderer.fontSize(font);
         truncateWithEllipsis(renderer, mScene.title.c_str(), room, title, sizeof(title));
         drawText(renderer, left, textBaselineCentered(centre - 6.0f, font), title, UITheme::kTextPrimary, font);
         char count[64];
         if (mSelected.empty())
            std::snprintf(count, sizeof(count), "%d note%s, %g beats", static_cast<int>(notes().size()), notes().size() == 1 ? "" : "s", mScene.clip->length);
         else
            std::snprintf(count, sizeof(count), "%d of %d selected", static_cast<int>(mSelected.size()), static_cast<int>(notes().size()));
         char shown[64];
         renderer.fontSize(UITheme::kSmallFontSize);
         truncateWithEllipsis(renderer, count, room, shown, sizeof(shown));
         drawText(renderer, left, textBaselineCentered(centre + 8.0f, UITheme::kSmallFontSize), shown, UITheme::kTextSecondary,
                  UITheme::kSmallFontSize);
      }

      void PianoRoll::renderRows(Renderer2D& renderer) const
      {
         const Rect& grid = mLayout.grid;
         fillRect(renderer, grid.x, grid.y, grid.w, grid.h, UITheme::kBgDark);
         const bool scale = mShowScale && mScene.scalePitches != 0;
         // Light rows are the scale's, or the white keys'; the root of a scale has a tint of its own.
         for (int pitch = pitchAt(grid.y + grid.h - 0.01f); pitch <= pitchAt(grid.y); ++pitch)
         {
            const int name = pitch % 12;
            const bool light = scale ? ((mScene.scalePitches >> name) & 1) != 0 : !kBlackKey[name];
            const float y = yOf(pitch);
            if (light)
               fillRect(renderer, grid.x, y, grid.w, mRowHeight, UITheme::kBgElevated);
            if (scale && name == mScene.scaleRoot)
               fillRect(renderer, grid.x, y, grid.w, mRowHeight, faded(UITheme::kAccentGreen, 0.13f));
            if (name == 0)
               fillRect(renderer, grid.x, y + mRowHeight - 1.0f, grid.w, 1.0f, UITheme::kModuleBorder);
            else if (mRowHeight >= kLabelRow)
               fillRect(renderer, grid.x, y + mRowHeight - 1.0f, grid.w, 1.0f, faded(UITheme::kBgTrack, 0.5f));
         }
      }

      void PianoRoll::renderBeatLines(Renderer2D& renderer, const Rect& area) const
      {
         const double spacing = mAxis.lineSpacing(grid(), 7.0f);
         const double end = mAxis.lastBeat();
         for (long long i = static_cast<long long>(std::ceil(mAxis.firstBeat / spacing - 1e-6));; ++i)
         {
            const double beat = static_cast<double>(i) * spacing;
            if (beat > end)
               break;
            const auto onLine = [&](double every)
            {
               const double lines = beat / every;
               return std::fabs(lines - std::round(lines)) < 1e-6;
            };
            const Color& color = onLine(kBeatsPerMeasure) ? UITheme::kModuleBorder : UITheme::kBgTrack;
            fillRect(renderer, mAxis.xOf(beat), area.y, 1.0f, area.h, onLine(1.0) ? color : faded(color, 0.6f));
         }
      }

      void PianoRoll::renderOutside(Renderer2D& renderer, const Rect& area) const
      {
         // Dimmed: what the clip's Start and Length leave out, and what is past its end.
         const double clipEnd = mGesture == Gesture::ClipEnd ? mNewEnd : mScene.clip->length;
         const float from = std::clamp(mAxis.xOf(mScene.region.start), area.x, area.x + area.w);
         const float to = std::clamp(mAxis.xOf(mGesture == Gesture::ClipEnd ? clipEnd : mScene.region.start + mScene.region.length),
                                     area.x, area.x + area.w);
         const Color shade = faded(UITheme::kBgDark, 0.6f);
         if (from > area.x)
            fillRect(renderer, area.x, area.y, from - area.x, area.h, shade);
         if (to < area.x + area.w)
            fillRect(renderer, to, area.y, area.x + area.w - to, area.h, shade);
         const float end = mAxis.xOf(clipEnd);
         if (end >= area.x && end <= area.x + area.w)
            fillRect(renderer, end - 1.0f, area.y, 2.0f, area.h, mGesture == Gesture::ClipEnd ? UITheme::kSelection : UITheme::kTextSecondary);
      }

      bool PianoRoll::covered(const Rect& rect, int pitch)
      {
         float& covered = mCoveredTo[static_cast<size_t>(std::clamp(pitch, 0, 127))];
         if (rect.x + rect.w < covered + 1.0f)
            return true;
         covered = rect.x + rect.w;
         return false;
      }

      void PianoRoll::renderGhosts(Renderer2D& renderer)
      {
         if (!mShowGhosts)
            return;
         const Rect& grid = mLayout.grid;
         const Color color = faded(UITheme::kTextSecondary, 0.35f);
         int budget = kGhostNotes;
         int looked = 20 * kGhostNotes; // a tiny loop in a long view has more passes than anyone can see
         for (const Ghost& ghost : mScene.ghosts)
         {
            const ClipRegion& region = ghost.region;
            if (!ghost.clip || ghost.clip->notes.empty() || region.length <= 0.0)
               continue;
            mCoveredTo.fill(-1.0e9f);
            // Both clips start together: beat `region.start` of the other is over the start of this one's part.
            const double origin = mScene.region.start;
            const double first = mAxis.firstBeat - origin;
            const double last = mAxis.lastBeat() - origin;
            const auto passes = region.loop ? static_cast<long long>(std::floor(last / region.length)) : 0ll;
            const size_t from = firstClipNoteFrom(*ghost.clip, region.start);
            for (long long pass = region.loop ? std::max(0ll, static_cast<long long>(std::floor(first / region.length)) - 1) : 0ll;
                 pass <= passes && budget > 0 && looked > 0; ++pass, --looked)
            {
               const double at = origin + static_cast<double>(pass) * region.length;
               for (size_t i = from; i < ghost.clip->notes.size() && budget > 0 && --looked > 0; ++i)
               {
                  ClipNote note = ghost.clip->notes[i];
                  const double x = note.start - region.start;
                  if (x >= region.length || x + at > mAxis.lastBeat())
                     break;
                  note.length = std::min(note.length, region.length - x);
                  note.start = x + at;
                  const int pitch = note.pitch + ghost.transpose;
                  if (note.end() < mAxis.firstBeat || pitch < 0 || pitch > 127)
                     continue;
                  note.pitch = static_cast<int16_t>(pitch);
                  const Rect rect = noteRect(note);
                  if (rect.y + rect.h < grid.y || rect.y > grid.y + grid.h || covered(rect, pitch))
                     continue;
                  fillRect(renderer, rect.x, rect.y + 1.0f, rect.w, std::max(1.0f, rect.h - 2.0f), color);
                  --budget;
               }
            }
         }
      }

      void PianoRoll::renderNote(Renderer2D& renderer, const ClipNote& note, bool selected, bool hovered) const
      {
         const Rect rect = noteRect(note);
         const float gap = rect.w > 4.0f ? 1.0f : 0.0f; // between two notes in a row
         const float strength = 0.55f + 0.45f * note.velocity;
         const Color& base = selected ? UITheme::kSelection : UITheme::kAccentAmber;
         // Mixed with the background rather than see-through: the lines must not run through a soft note.
         const Color& back = UITheme::kBgDark;
         const Color color(back.r + (base.r - back.r) * strength, back.g + (base.g - back.g) * strength, back.b + (base.b - back.b) * strength);
         fillRect(renderer, rect.x, rect.y, rect.w - gap, rect.h - 1.0f, color);
         if (selected || hovered)
            strokeRect(renderer, { rect.x, rect.y, rect.w - gap, rect.h - 1.0f }, UITheme::kTextPrimary);
         if (hovered && mHoverEdge && rect.w > 9.0f)
            fillRect(renderer, rect.x + rect.w - gap - 3.0f, rect.y, 3.0f, rect.h - 1.0f, UITheme::kTextPrimary);
         if (rect.w >= kLabelWidth && rect.h >= kLabelRow)
         {
            const float left = std::max(rect.x, mLayout.grid.x) + 3.0f; // stays in view while the note does
            if (left + kLabelWidth - 6.0f < rect.x + rect.w)
               drawText(renderer, left, textBaselineCentered(rect.y + 0.5f * (rect.h - 1.0f), UITheme::kSmallFontSize),
                        midiPitchName(note.pitch).c_str(), readableTextOn(base), UITheme::kSmallFontSize);
         }
      }

      void PianoRoll::renderNotes(Renderer2D& renderer)
      {
         const Rect& grid = mLayout.grid;
         const double last = mAxis.lastBeat();
         const double slack = static_cast<double>(kMinNoteWidth) / mAxis.pxPerBeat;
         const auto inRows = [&](int pitch)
         {
            const float y = yOf(pitch);
            return y + mRowHeight > grid.y && y < grid.y + grid.h;
         };
         mCoveredTo.fill(-1.0e9f);
         const auto& all = notes();
         for (size_t i = firstClipNoteFrom(*mScene.clip, mAxis.firstBeat - mScene.clip->maxNoteLength - slack); i < all.size(); ++i)
         {
            const ClipNote& note = all[i];
            if (note.start > last)
               break;
            if (mSelectedFlag[i] != 0 || note.end() + slack < mAxis.firstBeat || !inRows(note.pitch))
               continue;
            if (covered(noteRect(note), note.pitch))
            {
               ++mNotesCovered;
               continue;
            }
            ++mNotesDrawn;
            renderNote(renderer, note, false, static_cast<int>(i) == mHoverNote);
         }
         // The selection over the rest, where the drag has it.
         mCoveredTo.fill(-1.0e9f);
         for (const int index : mSelected)
         {
            const ClipNote note = moved(all[static_cast<size_t>(index)]);
            if (note.start > last || note.end() + slack < mAxis.firstBeat || !inRows(note.pitch))
               continue;
            if (covered(noteRect(note), note.pitch))
            {
               ++mNotesCovered;
               continue;
            }
            ++mNotesDrawn;
            renderNote(renderer, note, true, false);
         }
         if (mGesture == Gesture::Draw)
            renderNote(renderer, mAnchor, true, false);
      }

      void PianoRoll::renderCursor(Renderer2D& renderer) const
      {
         if (mGesture == Gesture::Box && mMoved)
         {
            const float x0 = mAxis.xOf(std::min(mStartBeat, mNowBeat));
            const float x1 = mAxis.xOf(std::max(mStartBeat, mNowBeat));
            const float y0 = mLayout.grid.y + (mTopPitch - std::max(mStartRow, mNowRow)) * mRowHeight;
            const float y1 = mLayout.grid.y + (mTopPitch - std::min(mStartRow, mNowRow)) * mRowHeight;
            fillRect(renderer, x0, y0, x1 - x0, y1 - y0, faded(UITheme::kSelection, 0.12f));
            strokeRect(renderer, { x0, y0, x1 - x0, y1 - y0 }, faded(UITheme::kSelection, 0.8f));
            return;
         }
         if (!mFocused || gestureActive())
            return;
         const double width = grid() > 0.0 ? grid() : 0.125;
         strokeRect(renderer, { mAxis.xOf(mCursorBeat), yOf(mCursorPitch), std::max(4.0f, static_cast<float>(width * mAxis.pxPerBeat)), mRowHeight },
                    faded(UITheme::kTextPrimary, 0.8f));
      }

      void PianoRoll::renderPlayhead(Renderer2D& renderer, const Rect& area) const
      {
         if (mScene.playhead < 0.0)
            return;
         const float x = mAxis.xOf(mScene.playhead);
         if (x >= area.x - 1.0f && x <= area.x + area.w)
            fillRect(renderer, x - 0.5f, area.y, 1.5f, area.h, mScene.recording ? UITheme::kRecord : UITheme::kAccentCyan);
      }

      void PianoRoll::renderRuler(Renderer2D& renderer) const
      {
         const Rect& ruler = mLayout.ruler;
         fillRect(renderer, 0.0f, ruler.y, mLayout.panel.w, ruler.h, UITheme::kBgTrack);
         clipTo(renderer, ruler);
         const double bars = std::max(kBeatsPerMeasure, mAxis.lineSpacing(kBeatsPerMeasure, 34.0f));
         const float font = UITheme::kSmallFontSize;
         for (long long i = static_cast<long long>(std::floor(mAxis.firstBeat / bars));; ++i)
         {
            const double beat = static_cast<double>(i) * bars;
            if (beat > mAxis.lastBeat())
               break;
            const float x = mAxis.xOf(beat);
            fillRect(renderer, x, ruler.y, 1.0f, ruler.h, UITheme::kModuleBorder);
            char number[24];
            std::snprintf(number, sizeof(number), "%lld", std::llround(beat / kBeatsPerMeasure) + 1);
            drawText(renderer, x + 4.0f, textBaselineCentered(ruler.y + 0.5f * ruler.h, font), number, UITheme::kTextPrimary, font);
         }
         renderOutside(renderer, ruler);
         // The handle that changes where the clip ends, and the cursor (where Paste goes).
         const float end = mAxis.xOf(mGesture == Gesture::ClipEnd ? mNewEnd : mScene.clip->length);
         fillRect(renderer, end - 4.0f, ruler.y + 3.0f, 8.0f, ruler.h - 6.0f, mGesture == Gesture::ClipEnd ? UITheme::kSelection : UITheme::kTextSecondary);
         if (mFocused)
            fillRect(renderer, mAxis.xOf(mCursorBeat) - 1.0f, ruler.y + ruler.h - 5.0f, 3.0f, 5.0f, UITheme::kTextPrimary);
         renderPlayhead(renderer, ruler);
         renderer.resetScissor();
      }

      void PianoRoll::renderKeys(Renderer2D& renderer) const
      {
         const Rect& keys = mLayout.keys;
         clipTo(renderer, keys);
         fillRect(renderer, keys.x, keys.y, keys.w, keys.h, UITheme::kKnobFg);
         const float font = std::min(UITheme::kSmallFontSize, mRowHeight - 1.0f);
         for (int pitch = pitchAt(keys.y + keys.h - 0.01f); pitch <= pitchAt(keys.y); ++pitch)
         {
            const int name = pitch % 12;
            const float y = yOf(pitch);
            const Color& key = kBlackKey[name] ? UITheme::kBgDark : UITheme::kKnobFg;
            if (pitch == mHeard)
               fillRect(renderer, keys.x, y, keys.w, mRowHeight, UITheme::kSelection);
            else if (kBlackKey[name])
               fillRect(renderer, keys.x, y, 0.62f * keys.w, mRowHeight, key);
            if (name == 0 || name == 5)
               fillRect(renderer, keys.x, y + mRowHeight - 1.0f, keys.w, 1.0f, faded(UITheme::kBgDark, 0.6f));
            // Every row where the text fits, else the Cs.
            if (mRowHeight < kLabelRow && (name != 0 || mRowHeight < 6.0f))
               continue;
            const std::string label = midiPitchName(pitch);
            renderer.fontSize(font);
            const float x = kBlackKey[name] ? keys.x + 4.0f : keys.x + keys.w - renderer.textWidth(label.c_str()) - 4.0f;
            drawText(renderer, x, textBaselineCentered(y + 0.5f * mRowHeight, font), label.c_str(),
                     readableTextOn(pitch == mHeard ? UITheme::kSelection : key), font);
         }
         fillRect(renderer, keys.x + keys.w - 1.0f, keys.y, 1.0f, keys.h, UITheme::kModuleBorder);
         renderer.resetScissor();
      }

      void PianoRoll::renderVelocity(Renderer2D& renderer) const
      {
         const Rect& lane = mLayout.velocity;
         fillRect(renderer, 0.0f, lane.y, mLayout.panel.w, lane.h, UITheme::kBgDark);
         drawText(renderer, 6.0f, textBaselineCentered(lane.y + 0.5f * lane.h, UITheme::kSmallFontSize), "Velocity",
                  UITheme::kTextSecondary, UITheme::kSmallFontSize);
         clipTo(renderer, lane);
         renderBeatLines(renderer, lane);

         // Bars closer than one is wide share one, as high as the loudest.
         const float bottom = lane.y + lane.h;
         float barX = 0.0f;
         float barTop = bottom;
         const auto finishBar = [&](bool selected)
         {
            if (barTop < bottom)
               fillRect(renderer, barX, barTop, kStemWidth, bottom - barTop, selected ? UITheme::kSelection : UITheme::kAccentAmber);
            barTop = bottom;
         };
         auto change = mVelocities.begin();
         const auto addBar = [&](int index, const ClipNote& note, bool selected)
         {
            while (change != mVelocities.end() && change->first < index)
               ++change;
            const bool changed = change != mVelocities.end() && change->first == index;
            const float x = mAxis.xOf(note.start);
            if (x >= barX + kStemWidth || barTop == bottom)
            {
               finishBar(selected);
               barX = x;
            }
            barTop = std::min(barTop, velocityY(changed ? change->second : note.velocity));
         };
         const auto& all = notes();
         const double first = mAxis.firstBeat - static_cast<double>(kStemWidth) / mAxis.pxPerBeat;
         for (size_t i = firstClipNoteFrom(*mScene.clip, first); i < all.size() && all[i].start <= mAxis.lastBeat(); ++i)
         {
            if (mSelectedFlag[i] == 0)
               addBar(static_cast<int>(i), all[i], false);
         }
         finishBar(false);
         change = mVelocities.begin();
         for (const int index : mSelected)
         {
            const ClipNote note = moved(all[static_cast<size_t>(index)]);
            if (note.start >= first && note.start <= mAxis.lastBeat())
               addBar(index, note, true);
         }
         finishBar(true);
         renderOutside(renderer, lane);
         renderPlayhead(renderer, lane);
         renderer.resetScissor();
         fillRect(renderer, 0.0f, lane.y, mLayout.panel.w, 1.0f, UITheme::kModuleBorder);
      }

      void PianoRoll::renderMenu(Renderer2D& renderer) const
      {
         const auto items = menuItems();
         if (items.empty())
            return;
         const MenuShape shape = menuShape();
         const Rect& rect = shape.rect;
         renderer.fillColor(UITheme::kToolbarBg);
         renderer.roundedRect(rect.x, rect.y, rect.w, rect.h, 5.0f);
         renderer.fill();
         renderer.strokeColor(UITheme::kModuleBorder);
         renderer.strokeWidth(themeBorderWidth());
         renderer.roundedRect(rect.x, rect.y, rect.w, rect.h, 5.0f);
         renderer.stroke();
         const float font = UITheme::kLabelFontSize;
         for (size_t i = 0; i < items.size(); ++i)
         {
            const Rect row = menuRowRect(shape, static_cast<int>(i));
            if (static_cast<int>(i) == mMenuRow)
               fillRect(renderer, row.x, row.y, row.w, row.h, UITheme::kBgTrack);
            const bool on = items[i].rfind("* ", 0) == 0;
            if (on)
            {
               renderer.fillColor(UITheme::kSelection);
               renderer.circle(row.x + 10.0f, row.y + 0.5f * row.h, 3.5f);
               renderer.fill();
            }
            drawText(renderer, row.x + 20.0f, textBaselineCentered(row.y + 0.5f * row.h, font), items[i].c_str() + (on ? 2 : 0),
                     UITheme::kTextPrimary, font);
         }
      }

      void PianoRoll::render(Renderer2D& renderer)
      {
         mNotesDrawn = 0;
         mNotesCovered = 0;
         if (!isOpen())
            return;
         const Rect& panel = mLayout.panel;
         fillRect(renderer, panel.x, panel.y, panel.w, panel.h, UITheme::kBgDark);
         clipTo(renderer, mLayout.grid);
         renderRows(renderer);
         renderBeatLines(renderer, mLayout.grid);
         renderGhosts(renderer);
         renderNotes(renderer);
         renderOutside(renderer, mLayout.grid);
         renderCursor(renderer);
         renderPlayhead(renderer, mLayout.grid);
         renderer.resetScissor();
         renderKeys(renderer);
         renderVelocity(renderer);
         renderRuler(renderer);
         renderHeader(renderer);
         renderMenu(renderer);
      }

   } // namespace wasm
} // namespace bespoke
