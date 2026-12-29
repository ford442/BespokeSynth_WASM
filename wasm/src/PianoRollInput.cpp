/**
 * BespokeSynth WASM - Piano roll: pointer, wheel, touch, keyboard and menus
 *
 * A press starts a gesture and the release ends it; only the release edits the clip. Positions are
 * kept in beats and pitches, so a view that scrolls under a held pointer does not move its start.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/PianoRoll.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr int kModShift = 1;
         constexpr int kModAlt = 2;
         constexpr int kModCommand = 4 | 8; // Ctrl or Cmd

         constexpr int kKeyBackspace = 8;
         constexpr int kKeyEnter = 13;
         constexpr int kKeyEscape = 27;
         constexpr int kKeyPageUp = 33;
         constexpr int kKeyPageDown = 34;
         constexpr int kKeyEnd = 35;
         constexpr int kKeyHome = 36;
         constexpr int kKeyLeft = 37;
         constexpr int kKeyUp = 38;
         constexpr int kKeyRight = 39;
         constexpr int kKeyDown = 40;
         constexpr int kKeyDelete = 46;
         constexpr int kKeyA = 65;
         constexpr int kKeyD = 68;
         constexpr int kKeyMenu = 93;
         constexpr int kKeyF10 = 121;

         constexpr float kDragSlop = 4.0f;
         constexpr float kEdgeZone = 8.0f; // at the right end of a note: a drag there resizes
         constexpr float kStemZone = 6.0f; // around a bar of the velocity lane
         constexpr float kSplitter = 5.0f;
         constexpr float kMenuRowHeight = 30.0f;
         constexpr float kTouchMenuRowHeight = 44.0f; // on a small screen
         constexpr float kMenuColumn = 136.0f;
         constexpr float kMenuPad = 4.0f;
         constexpr float kMenuMargin = 4.0f;
         constexpr double kLeastStep = 0.125; // of keys and drags with snap off
         constexpr const char* kMarked = "* ";

         std::string unmarked(const std::string& label)
         {
            return label.rfind(kMarked, 0) == 0 ? label.substr(2) : label;
         }
      }

      // --- Pointer -------------------------------------------------------------------------------

      void PianoRoll::beginGesture(Gesture gesture, float x, float y)
      {
         mGesture = gesture;
         mStartX = mLastX = x;
         mStartY = mLastY = y;
         mStartBeat = mNowBeat = mAxis.beatAt(x);
         mStartRow = mNowRow = mTopPitch - (y - mLayout.grid.y) / mRowHeight;
         mMoved = false;
         mMoveBeats = 0.0;
         mMovePitches = 0;
         mLonger = 0.0;
         mVelocities.clear();
      }

      void PianoRoll::pointerDown(float x, float y, int button, int modifiers)
      {
         if (!isOpen())
            return;
         cancelGesture();
         mFocused = true;
         if (mMenu != Menu::None)
         {
            const int row = menuRowAt(x, y);
            if (row >= 0)
               runMenuRow(row);
            else if (!menuRect().contains(x, y))
               mMenu = Menu::None;
            if (isOpen())
               beginGesture(Gesture::Swallow, x, y);
            return;
         }
         if (button == 1)
         {
            beginGesture(Gesture::Pan, x, y);
            return;
         }
         if (button == 2)
         {
            longPress(x, y);
            beginGesture(Gesture::Swallow, x, y);
            return;
         }
         if (!mLayout.full && y < mLayout.panel.y + kSplitter)
         {
            beginGesture(Gesture::Splitter, x, y);
         }
         else if (mLayout.header.contains(x, y))
         {
            beginGesture(Gesture::Swallow, x, y);
            pressHeader(x, y);
         }
         else if (mLayout.ruler.contains(x, y))
         {
            const bool atEnd = std::fabs(x - mAxis.xOf(mScene.clip->length)) <= kEdgeZone;
            beginGesture(atEnd ? Gesture::ClipEnd : Gesture::Swallow, x, y);
            mNewEnd = mScene.clip->length;
            if (!atEnd)
               mCursorBeat = std::clamp(floorBeat(mStartBeat, grid()), 0.0, kMaxClipBeats - 1.0);
         }
         else if (mLayout.keys.contains(x, y))
         {
            beginGesture(Gesture::Keys, x, y);
            hear(pitchAt(y), mNewVelocity);
         }
         else if (mLayout.velocity.contains(x, y))
         {
            beginGesture(Gesture::Velocity, x, y);
            pressVelocity(x, y);
         }
         else if (mLayout.grid.contains(x, y))
         {
            pressGrid(x, y, modifiers);
         }
         else
         {
            beginGesture(Gesture::Swallow, x, y);
         }
      }

      void PianoRoll::pressGrid(float x, float y, int modifiers)
      {
         const bool shift = (modifiers & kModShift) != 0;
         const int index = noteAt(x, y);
         if (index >= 0)
         {
            mAnchor = notes()[static_cast<size_t>(index)];
            mWasSelected = isSelected(index);
            const Rect rect = noteRect(mAnchor);
            mOnEdge = x >= rect.x + rect.w - std::min(kEdgeZone, rect.w / 3.0f);
            beginGesture(Gesture::Press, x, y);
            mCursorBeat = mAnchor.start;
            mCursorPitch = mAnchor.pitch;
            if (shift)
            {
               std::vector<int> selected = mSelected;
               if (mWasSelected)
                  selected.erase(std::find(selected.begin(), selected.end(), index));
               else
                  selected.push_back(index);
               setSelection(std::move(selected));
               if (mWasSelected)
                  mGesture = Gesture::Swallow;
            }
            else if (!mWasSelected)
            {
               selectOnly(index);
            }
            hear(mAnchor.pitch, mAnchor.velocity);
            return;
         }

         const double beat = std::clamp(floorBeat(mAxis.beatAt(x), grid()), 0.0, kMaxClipBeats - 1.0);
         mCursorBeat = beat;
         mCursorPitch = pitchAt(y);
         if (mTool == Tool::Select || shift)
         {
            beginGesture(Gesture::Box, x, y);
            mBoxBase = shift ? mSelected : std::vector<int>{};
            if (!shift)
               setSelection({});
            return;
         }
         setSelection({});
         if (!hasRoomFor(1))
         {
            beginGesture(Gesture::Swallow, x, y);
            return;
         }
         beginGesture(Gesture::Draw, x, y);
         mAnchor = {};
         mAnchor.start = beat;
         mAnchor.pitch = static_cast<int16_t>(inScale(mCursorPitch, 0));
         mAnchor.length = mNewLength > 0.0 ? mNewLength : (grid() > 0.0 ? grid() : 0.25);
         mAnchor.velocity = mNewVelocity;
         hear(mAnchor.pitch, mAnchor.velocity);
      }

      void PianoRoll::pressHeader(float x, float y)
      {
         for (size_t i = 0; i < mLayout.buttons.size(); ++i)
         {
            const Rect& rect = mLayout.buttons[i];
            if (!rect.contains(x, y))
               continue;
            const float below = mLayout.header.y + mLayout.header.h;
            switch (static_cast<Button>(i))
            {
               case Button::Draw: setTool(Tool::Draw); break;
               case Button::Select: setTool(Tool::Select); break;
               case Button::Snap: openMenuAt(Menu::Snap, rect.x, below); break;
               case Button::Scale: mShowScale = !mShowScale; break;
               case Button::Edit: openMenuAt(Menu::Edit, rect.x, below); break;
               case Button::View: openMenuAt(Menu::View, rect.x, below); break;
               case Button::Close: close(); break;
               case Button::Count: break;
            }
            return;
         }
      }

      void PianoRoll::pointerMove(float x, float y)
      {
         if (!isOpen())
            return;
         if (mGesture != Gesture::None)
         {
            updateGesture(x, y);
            return;
         }
         if (mMenu != Menu::None)
         {
            const int row = menuRowAt(x, y);
            if (row >= 0)
               mMenuRow = row;
            return;
         }
         updateHover(x, y);
      }

      void PianoRoll::updateHover(float x, float y)
      {
         mHoverNote = noteAt(x, y);
         mHoverEdge = false;
         if (mHoverNote < 0)
            return;
         const Rect rect = noteRect(notes()[static_cast<size_t>(mHoverNote)]);
         mHoverEdge = x >= rect.x + rect.w - std::min(kEdgeZone, rect.w / 3.0f);
      }

      void PianoRoll::scrollAtEdges(float x, float y)
      {
         // Past an edge of the grid, each move of the pointer scrolls by a part of how far it is out.
         const Rect& view = mLayout.grid;
         const float outX = x < view.x ? x - view.x : std::max(0.0f, x - (view.x + view.w));
         const float outY = y < view.y ? y - view.y : std::max(0.0f, y - (view.y + view.h));
         mAxis.firstBeat += 0.25 * static_cast<double>(outX) / mAxis.pxPerBeat;
         mTopPitch -= 0.25f * outY / mRowHeight;
         clampView();
      }

      void PianoRoll::updateGesture(float x, float y)
      {
         const float fromX = std::exchange(mLastX, x);
         const float fromY = std::exchange(mLastY, y);
         const bool settled = mGesture == Gesture::Press || mGesture == Gesture::Draw || mGesture == Gesture::Box ||
                              mGesture == Gesture::ClipEnd;
         if (settled && !mMoved && std::hypot(x - mStartX, y - mStartY) < kDragSlop)
            return;
         mMoved = true;
         if (mGesture == Gesture::Press)
            mGesture = mOnEdge ? Gesture::Resize : Gesture::Move;
         if (mGesture == Gesture::Move || mGesture == Gesture::Resize || mGesture == Gesture::Draw || mGesture == Gesture::Box)
            scrollAtEdges(x, y);
         mNowBeat = mAxis.beatAt(x);
         mNowRow = mTopPitch - (y - mLayout.grid.y) / mRowHeight;
         const double step = grid() > 0.0 ? grid() : kLeastStep;
         switch (mGesture)
         {
            case Gesture::Move:
            {
               // A note played off the grid stays where it is in time while only its pitch is dragged.
               const double by = mNowBeat - mStartBeat;
               mMoveBeats = std::fabs(by) < 0.5 * grid() ? 0.0 : snapBeat(mAnchor.start + by, grid()) - mAnchor.start;
               mMovePitches = static_cast<int>(std::floor(mNowRow) - std::floor(mStartRow));
               limitMove(mMoveBeats, mMovePitches);
               hear(moved(mAnchor).pitch, mAnchor.velocity);
               break;
            }
            case Gesture::Resize:
               mLonger = snapBeat(mAnchor.end() + mNowBeat - mStartBeat, grid()) - mAnchor.end();
               break;
            case Gesture::Draw:
               mAnchor.length = grid() > 0.0 ? std::max(step, floorBeat(mNowBeat, grid()) + step - mAnchor.start)
                                             : std::max(1.0 / 32.0, snapBeat(mNowBeat, 0.0) - mAnchor.start);
               break;
            case Gesture::Box:
               updateBox();
               break;
            case Gesture::Velocity:
               paintVelocity(fromX, fromY, x, y);
               break;
            case Gesture::Keys:
               hear(pitchAt(y), mNewVelocity);
               break;
            case Gesture::ClipEnd:
               mNewEnd = std::clamp(snapBeat(mNowBeat, grid()), step, kMaxClipBeats);
               break;
            case Gesture::Splitter:
               mHeightFraction = std::clamp((mViewHeight - y) / std::max(1.0f, mViewHeight - mTop), 0.1f, 1.0f);
               layOut();
               break;
            case Gesture::Pan:
               mAxis.firstBeat -= static_cast<double>(x - fromX) / mAxis.pxPerBeat;
               mTopPitch += (y - fromY) / mRowHeight;
               clampView();
               break;
            default:
               break;
         }
      }

      void PianoRoll::pointerUp(float x, float y)
      {
         (void)x;
         (void)y;
         if (!isOpen())
            return;
         finishGesture();
      }

      void PianoRoll::finishGesture()
      {
         hush();
         switch (mGesture)
         {
            case Gesture::Press:
               // A click on one of several selected notes leaves that one.
               if (mWasSelected)
                  selectNotes({ mAnchor });
               announceSelection("Selected");
               break;
            case Gesture::Move:
            {
               const ClipNote to = moved(mAnchor);
               moveSelection(mMoveBeats, mMovePitches, false);
               mCursorBeat = to.start;
               mCursorPitch = to.pitch;
               announceSelection("Moved");
               break;
            }
            case Gesture::Resize:
               resizeSelection(mLonger, false);
               announceSelection("Resized");
               break;
            case Gesture::Draw:
            {
               NoteClip next = *mScene.clip;
               next.notes.push_back(mAnchor);
               if (mMoved)
                  mNewLength = mAnchor.length;
               const int added = static_cast<int>(next.notes.size()) - 1;
               commit(std::move(next), { added });
               announceSelection("Added");
               break;
            }
            case Gesture::Box:
               if (mMoved)
                  announceSelection("Selected");
               break;
            case Gesture::Velocity:
               if (!mVelocities.empty())
               {
                  NoteClip next = *mScene.clip;
                  for (const auto& [index, velocity] : mVelocities)
                     next.notes[static_cast<size_t>(index)].velocity = velocity;
                  mNewVelocity = mVelocities.back().second;
                  commit(std::move(next), std::vector<int>(mSelected));
               }
               break;
            case Gesture::ClipEnd:
               setClipLength(mNewEnd);
               break;
            default:
               break;
         }
         mGesture = Gesture::None;
         mVelocities.clear();
      }

      void PianoRoll::cancelGesture()
      {
         hush();
         if (mGesture == Gesture::Box)
            setSelection(mBoxBase);
         mGesture = Gesture::None;
         mVelocities.clear();
      }

      ClipNote PianoRoll::moved(const ClipNote& note) const
      {
         if (mGesture == Gesture::Move)
            return changedBy(note, mMoveBeats, mMovePitches, 0.0);
         if (mGesture == Gesture::Resize)
            return changedBy(note, 0.0, 0, mLonger);
         return note;
      }

      void PianoRoll::updateBox()
      {
         const double from = std::min(mStartBeat, mNowBeat);
         const double to = std::max(mStartBeat, mNowBeat);
         const float low = std::min(mStartRow, mNowRow);
         const float high = std::max(mStartRow, mNowRow);
         std::vector<int> selected = mBoxBase;
         for (size_t i = firstClipNoteFrom(*mScene.clip, from - mScene.clip->maxNoteLength); i < notes().size(); ++i)
         {
            const ClipNote& note = notes()[i];
            if (note.start > to)
               break;
            const auto row = static_cast<float>(note.pitch);
            if (note.end() >= from && row < high && row + 1.0f > low)
               selected.push_back(static_cast<int>(i));
         }
         setSelection(std::move(selected));
      }

      // --- Velocity lane -------------------------------------------------------------------------

      float PianoRoll::velocityAt(float y) const
      {
         const float top = velocityY(1.0f);
         const float bottom = velocityY(0.0f);
         return std::clamp((bottom - y) / std::max(1.0f, bottom - top), 1.0f / 127.0f, 1.0f);
      }

      void PianoRoll::pressVelocity(float x, float y)
      {
         mVelocityRelative = false;
         mVelocityOfSelected = false;
         float nearest = 1.0e9f;
         const double reach = static_cast<double>(kStemZone) / mAxis.pxPerBeat;
         const double beat = mAxis.beatAt(x);
         for (size_t i = firstClipNoteFrom(*mScene.clip, beat - reach); i < notes().size() && notes()[i].start <= beat + reach; ++i)
         {
            if (!isSelected(static_cast<int>(i)))
               continue;
            mVelocityOfSelected = true;
            const float away = std::fabs(velocityY(notes()[i].velocity) - y);
            if (away < nearest)
            {
               nearest = away;
               mAnchor = notes()[i];
            }
         }
         mVelocityRelative = mVelocityOfSelected && mSelected.size() > 1;
         if (!mVelocityRelative)
            paintVelocity(x, y, x, y);
      }

      void PianoRoll::paintVelocity(float fromX, float fromY, float x, float y)
      {
         if (mVelocityRelative)
         {
            const float by = velocityAt(y) - velocityAt(mStartY);
            mVelocities.clear();
            for (const int index : mSelected)
               mVelocities.emplace_back(index, std::clamp(notes()[static_cast<size_t>(index)].velocity + by, 1.0f / 127.0f, 1.0f));
            return;
         }
         // Every bar between the last position and this one, on the line between them.
         const double from = mAxis.beatAt(std::min(fromX, x) - kStemZone);
         const double to = mAxis.beatAt(std::max(fromX, x) + kStemZone);
         for (size_t i = firstClipNoteFrom(*mScene.clip, from); i < notes().size() && notes()[i].start <= to; ++i)
         {
            const int index = static_cast<int>(i);
            if (mVelocityOfSelected && !isSelected(index))
               continue;
            const float stem = std::clamp(mAxis.xOf(notes()[i].start), std::min(fromX, x), std::max(fromX, x));
            const float along = x == fromX ? 1.0f : (stem - fromX) / (x - fromX);
            const float velocity = velocityAt(fromY + along * (y - fromY));
            const auto at = std::lower_bound(mVelocities.begin(), mVelocities.end(), index, [](const auto& entry, int wanted)
                                             {
                                                return entry.first < wanted;
                                             });
            if (at != mVelocities.end() && at->first == index)
               at->second = velocity;
            else
               mVelocities.insert(at, { index, velocity });
         }
      }

      // --- Hearing notes -------------------------------------------------------------------------

      void PianoRoll::hear(int pitch, float velocity)
      {
         if (!mHearNotes || pitch == mHeard)
            return;
         mHeard = pitch;
         mHost.hearNote(pitch, velocity, true);
      }

      void PianoRoll::hush()
      {
         if (mHeard < 0)
            return;
         mHeard = -1;
         mHost.hearNothing();
      }

      // --- Wheel and touch -----------------------------------------------------------------------

      void PianoRoll::wheel(float deltaX, float deltaY, float x, float y, int modifiers)
      {
         if (!isOpen())
            return;
         if ((modifiers & kModCommand) != 0) // also how a trackpad's pinch arrives
         {
            const float factor = std::exp(-0.004f * std::clamp(deltaY, -400.0f, 400.0f));
            const bool rows = mLayout.keys.contains(x, y) || (modifiers & kModShift) != 0;
            pinch(rows ? 1.0f : factor, rows ? factor : 1.0f, x, y, 0.0f, 0.0f);
            return;
         }
         // The ruler and the velocity lane have only a time axis: a plain wheel scrolls it there.
         const bool sideways = (modifiers & kModShift) != 0 || mLayout.ruler.contains(x, y) || mLayout.velocity.contains(x, y);
         if (sideways && deltaX == 0.0f)
            std::swap(deltaX, deltaY);
         pinch(1.0f, 1.0f, x, y, -deltaX, -deltaY);
      }

      void PianoRoll::pinch(float factorX, float factorY, float x, float y, float dx, float dy)
      {
         if (!isOpen() || !(factorX > 0.0f) || !(factorY > 0.0f) || !std::isfinite(factorX + factorY + x + y + dx + dy))
            return;
         if (factorX != 1.0f)
            mAxis.zoomAt(std::max(x, mLayout.grid.x), static_cast<double>(factorX), minPxPerBeat(), 640.0);
         if (factorY != 1.0f)
         {
            const float row = mTopPitch - (y - mLayout.grid.y) / mRowHeight;
            mRowHeight *= factorY;
            clampView(); // the limits of the height first
            mTopPitch = row + (y - mLayout.grid.y) / mRowHeight;
         }
         mAxis.firstBeat -= static_cast<double>(dx) / mAxis.pxPerBeat;
         mTopPitch += dy / mRowHeight;
         clampView();
      }

      void PianoRoll::longPress(float x, float y)
      {
         if (!isOpen())
            return;
         cancelGesture();
         if (!mLayout.grid.contains(x, y))
            return;
         const int index = noteAt(x, y);
         if (index >= 0 && !isSelected(index))
            selectOnly(index);
         mCursorBeat = std::clamp(floorBeat(mAxis.beatAt(x), grid()), 0.0, kMaxClipBeats - 1.0); // where Paste goes
         mCursorPitch = pitchAt(y);
         openMenuAt(Menu::Edit, x, y);
      }

      // --- Menus ---------------------------------------------------------------------------------

      void PianoRoll::openMenuAt(Menu menu, float x, float y)
      {
         mMenu = menu;
         mMenuX = x;
         mMenuY = y;
         mMenuRow = menu == Menu::Snap ? mSnap : 0;
         const auto items = menuItems();
         if (mMenuRow < static_cast<int>(items.size()))
            announce("Menu, " + unmarked(items[static_cast<size_t>(mMenuRow)]));
      }

      std::vector<std::string> PianoRoll::menuItems() const
      {
         std::vector<std::string> items;
         const auto setting = [&](bool on, const char* label)
         {
            items.push_back(std::string(on ? kMarked : "") + label);
         };
         const bool scale = mScene.scalePitches != 0;
         switch (mMenu)
         {
            case Menu::Snap:
               for (int i = 0; i < kBeatSnapCount; ++i)
                  setting(i == mSnap, kBeatSnaps[i].label);
               break;
            case Menu::Edit:
               if (!mSelected.empty())
               {
                  items.insert(items.end(), { "Delete", "Cut", "Copy", "Duplicate" });
                  if (scale)
                     items.push_back("Move into scale");
               }
               if (!mCopied.empty())
                  items.push_back("Paste");
               items.push_back("Select all");
               break;
            case Menu::View:
               if (scale)
               {
                  setting(mShowScale, "Show scale");
                  setting(mSnapToScale, "Snap to scale");
               }
               setting(mShowGhosts, "Other clips");
               setting(mHearNotes, "Hear notes");
               items.insert(items.end(), { "Zoom in", "Zoom out", "Show all", "Clip longer", "Clip shorter" });
               break;
            case Menu::None:
               break;
         }
         return items;
      }

      bool PianoRoll::runMenuItem(const std::string& label)
      {
         const auto items = menuItems();
         const auto it = std::find_if(items.begin(), items.end(), [&](const std::string& item)
                                      {
                                         return unmarked(item) == unmarked(label);
                                      });
         if (it == items.end())
            return false;
         runMenuRow(static_cast<int>(it - items.begin()));
         return true;
      }

      void PianoRoll::runMenuRow(int row)
      {
         const auto items = menuItems();
         if (row < 0 || row >= static_cast<int>(items.size()))
            return;
         const std::string item = unmarked(items[static_cast<size_t>(row)]);
         const Menu menu = std::exchange(mMenu, Menu::None);
         if (menu == Menu::Snap)
         {
            setSnap(row);
            return;
         }
         const auto toggle = [&](bool& setting)
         {
            setting = !setting;
            announce(item + (setting ? " on" : " off"));
         };
         const float middle = mLayout.grid.x + 0.5f * mLayout.grid.w;
         if (item == "Delete")
            deleteSelection();
         else if (item == "Cut")
         {
            (void)copyText();
            deleteSelection();
         }
         else if (item == "Copy")
            (void)copyText();
         else if (item == "Duplicate")
            duplicateSelection();
         else if (item == "Move into scale")
            moveIntoScale();
         else if (item == "Paste")
            (void)pasteText(std::string(mCopied));
         else if (item == "Select all")
            selectAll();
         else if (item == "Show scale")
            toggle(mShowScale);
         else if (item == "Snap to scale")
            toggle(mSnapToScale);
         else if (item == "Other clips")
            toggle(mShowGhosts);
         else if (item == "Hear notes")
            toggle(mHearNotes);
         else if (item == "Zoom in")
            pinch(1.5f, 1.0f, middle, mLayout.grid.y, 0.0f, 0.0f);
         else if (item == "Zoom out")
            pinch(1.0f / 1.5f, 1.0f, middle, mLayout.grid.y, 0.0f, 0.0f);
         else if (item == "Show all")
            showAll();
         else if (item == "Clip longer")
            setClipLength((std::floor(mScene.clip->length / kBeatsPerMeasure + 1e-6) + 1.0) * kBeatsPerMeasure);
         else if (item == "Clip shorter")
            setClipLength(std::max(1.0, std::ceil(mScene.clip->length / kBeatsPerMeasure - 1e-6) - 1.0) * kBeatsPerMeasure);
      }

      PianoRoll::MenuShape PianoRoll::menuShape() const
      {
         MenuShape shape;
         const int count = std::max(1, static_cast<int>(menuItems().size()));
         const float room = mViewHeight - 2.0f * (kMenuMargin + kMenuPad);
         shape.rowHeight = mLayout.full ? kTouchMenuRowHeight : kMenuRowHeight;
         shape.rows = std::clamp(static_cast<int>(room / shape.rowHeight), 1, count);
         const int columns = (count + shape.rows - 1) / shape.rows;
         shape.rows = (count + columns - 1) / columns;
         shape.columnWidth = kMenuColumn;
         const float width = static_cast<float>(columns) * kMenuColumn + 2.0f * kMenuPad;
         const float height = static_cast<float>(shape.rows) * shape.rowHeight + 2.0f * kMenuPad;
         shape.rect = { std::max(kMenuMargin, std::min(mMenuX, mViewWidth - width - kMenuMargin)),
                        std::max(kMenuMargin, std::min(mMenuY, mViewHeight - height - kMenuMargin)), width, height };
         return shape;
      }

      PianoRoll::Rect PianoRoll::menuRowRect(const MenuShape& shape, int row) const
      {
         return { shape.rect.x + kMenuPad + static_cast<float>(row / shape.rows) * shape.columnWidth,
                  shape.rect.y + kMenuPad + static_cast<float>(row % shape.rows) * shape.rowHeight, shape.columnWidth, shape.rowHeight };
      }

      int PianoRoll::menuRowAt(float x, float y) const
      {
         const MenuShape shape = menuShape();
         const int count = static_cast<int>(menuItems().size());
         for (int row = 0; row < count; ++row)
         {
            if (menuRowRect(shape, row).contains(x, y))
               return row;
         }
         return -1;
      }

      bool PianoRoll::menuKey(int keyCode)
      {
         const int count = static_cast<int>(menuItems().size());
         if (keyCode == kKeyEscape || count == 0)
         {
            mMenu = Menu::None;
            announceCursor();
            return true;
         }
         if (keyCode == kKeyEnter)
         {
            runMenuRow(mMenuRow);
            return true;
         }
         if (keyCode == kKeyLeft || keyCode == kKeyRight)
         {
            // Along the three menus, as in a menu bar.
            constexpr Menu kOrder[] = { Menu::Snap, Menu::Edit, Menu::View };
            const int at = mMenu == Menu::Snap ? 0 : (mMenu == Menu::Edit ? 1 : 2);
            openMenuAt(kOrder[(at + (keyCode == kKeyRight ? 1 : 2)) % 3], mMenuX, mMenuY);
            return true;
         }
         if (keyCode == kKeyUp || keyCode == kKeyDown)
         {
            mMenuRow = (mMenuRow + (keyCode == kKeyDown ? 1 : count - 1)) % count;
            const std::string item = menuItems()[static_cast<size_t>(mMenuRow)];
            announce(unmarked(item) + (unmarked(item) != item ? ", on" : ""));
         }
         return true;
      }

      // --- Keyboard ------------------------------------------------------------------------------

      void PianoRoll::nudge(Nudge kind, double beats, int pitches)
      {
         const int at = mSelected.empty() ? noteAtCursor() : -1;
         if (mSelected.empty() && at < 0)
            return;
         if (at >= 0)
            selectOnly(at);
         const bool merge = mLastNudge == kind;
         const auto before = mScene.clip;
         if (kind == Nudge::Move)
            moveSelection(beats, pitches, merge);
         else if (kind == Nudge::Resize)
            resizeSelection(beats, merge);
         else
            changeVelocity(static_cast<float>(pitches) * 5.0f / 127.0f, merge);
         if (mScene.clip != before)
            mLastNudge = kind;
         if (!mSelected.empty())
         {
            const ClipNote& first = notes()[static_cast<size_t>(mSelected.front())];
            mCursorBeat = first.start;
            if (kind == Nudge::Move)
            {
               mCursorPitch = first.pitch;
               showBeat(first.start);
               showPitch(first.pitch);
               if (mHearNotes && pitches != 0)
                  mHost.hearNote(first.pitch, first.velocity, false);
            }
            announceSelection(kind == Nudge::Move ? "Moved" : (kind == Nudge::Resize ? "Resized" : "Velocity of"));
         }
         if (at >= 0)
            setSelection({}); // it was only under the cursor
      }

      bool PianoRoll::key(int keyCode, int modifiers)
      {
         if (!hasFocus())
            return false;
         const bool command = (modifiers & kModCommand) != 0;
         const bool shift = (modifiers & kModShift) != 0;
         if (mMenu != Menu::None)
            return command ? false : menuKey(keyCode);
         if ((modifiers & kModAlt) != 0)
            return false;

         const double step = grid() > 0.0 ? grid() : kLeastStep;
         switch (keyCode)
         {
            case kKeyEscape:
               if (gestureActive())
               {
                  cancelGesture();
               }
               else if (!mSelected.empty())
               {
                  setSelection({});
                  announce("Nothing selected");
               }
               else
               {
                  close();
               }
               return true;
            case kKeyEnter:
               enterAtCursor();
               return true;
            case kKeyDelete:
            case kKeyBackspace:
               if (mSelected.empty() && noteAtCursor() >= 0)
                  selectOnly(noteAtCursor());
               deleteSelection();
               return true;
            case kKeyLeft:
            case kKeyRight:
            {
               const int direction = keyCode == kKeyRight ? 1 : -1;
               if (command)
                  jumpToNote(direction);
               else if (shift)
                  nudge(Nudge::Resize, direction * step, 0);
               else if (!mSelected.empty())
                  nudge(Nudge::Move, direction * step, 0);
               else if (direction > 0)
                  moveCursor(floorBeat(mCursorBeat, step) + step, mCursorPitch, true);
               else
                  moveCursor(std::ceil(mCursorBeat / step - 1e-6) * step - step, mCursorPitch, true);
               return true;
            }
            case kKeyUp:
            case kKeyDown:
            {
               const int direction = keyCode == kKeyUp ? 1 : -1;
               if (command)
                  nudge(Nudge::Velocity, 0.0, direction);
               else if (!mSelected.empty())
                  nudge(Nudge::Move, 0.0, direction * (shift ? 12 : 1));
               else
                  moveCursor(mCursorBeat, mCursorPitch + direction * (shift ? 12 : 1), true);
               return true;
            }
            case kKeyPageUp:
            case kKeyPageDown:
               if (shift || command)
                  return false; // Shift and 33 is "!": the canvas zooms to fit
               moveCursor(mCursorBeat, mCursorPitch + (keyCode == kKeyPageUp ? 12 : -12), true);
               return true;
            case kKeyHome:
            case kKeyEnd:
               moveCursor(keyCode == kKeyHome ? 0.0 : std::max(0.0, mScene.clip->length - step), mCursorPitch, true);
               return true;
            case kKeyA:
               if (command)
                  selectAll();
               return command;
            case kKeyD:
               if (command)
                  duplicateSelection();
               return command;
            case kKeyMenu:
            case kKeyF10:
               if (keyCode == kKeyF10 && !shift)
                  return false;
               openMenuAt(Menu::Edit, std::clamp(mAxis.xOf(mCursorBeat), mLayout.grid.x, mLayout.grid.x + mLayout.grid.w),
                          std::clamp(yOf(mCursorPitch - 1), mLayout.grid.y, mLayout.grid.y + mLayout.grid.h));
               return true;
            default:
               return false;
         }
      }

   } // namespace wasm
} // namespace bespoke
