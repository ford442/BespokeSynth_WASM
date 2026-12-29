/**
 * BespokeSynth WASM - Piano roll: view, selection and edits
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/PianoRoll.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <tuple>
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kHeaderHeight = 44.0f; // a finger's width, like every button in it
         constexpr float kRulerHeight = 20.0f;
         constexpr float kKeysWidth = 52.0f;
         constexpr float kVelocityHeight = 60.0f;
         constexpr float kSmallVelocityHeight = 44.0f;
         constexpr float kButtonInset = 2.0f;
         constexpr float kButtonWidths[] = { 54.0f, 60.0f, 92.0f, 104.0f, 50.0f, 54.0f, 44.0f };
         constexpr float kLeastTitle = 60.0f;

         /** With less canvas than this the editor takes all of it. */
         constexpr float kFullBelow = 420.0f;
         constexpr float kLeastPanel = 240.0f;
         constexpr float kLeastCanvas = 80.0f;

         constexpr float kLeastRow = 5.0f;
         constexpr float kLeastPxPerBeat = 8.0f;
         constexpr double kBeatsAfterEnd = 4.0 * kBeatsPerMeasure;
         constexpr int kPitches = 128;
         constexpr float kLeastVelocity = 1.0f / 127.0f;

         bool sameNote(const ClipNote& a, const ClipNote& b)
         {
            return a.start == b.start && a.length == b.length && a.pitch == b.pitch && a.velocity == b.velocity;
         }

         bool noteOrder(const ClipNote& a, const ClipNote& b)
         {
            return a.start < b.start || (a.start == b.start && a.pitch < b.pitch);
         }

         std::string placeName(double beat)
         {
            const double bar = std::floor(beat / kBeatsPerMeasure + 1e-9);
            char text[64];
            std::snprintf(text, sizeof(text), "bar %d beat %.4g", static_cast<int>(bar) + 1,
                          std::max(0.0, beat - bar * kBeatsPerMeasure) + 1.0);
            return text;
         }

         std::string beatsName(double beats)
         {
            char text[48];
            std::snprintf(text, sizeof(text), "%.4g beat%s", beats, beats == 1.0 ? "" : "s");
            return text;
         }

         std::string noteText(const ClipNote& note)
         {
            char velocity[24];
            std::snprintf(velocity, sizeof(velocity), ", velocity %d", static_cast<int>(std::lround(note.velocity * 127.0f)));
            return midiPitchName(note.pitch) + ", " + placeName(note.start) + ", " + beatsName(note.length) + velocity;
         }
      }

      std::string midiPitchName(int pitch)
      {
         static const char* const kNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
         pitch = std::clamp(pitch, 0, 127);
         return kNames[pitch % 12] + std::to_string(pitch / 12 - 1);
      }

      // --- View ----------------------------------------------------------------------------------

      void PianoRoll::setView(float viewWidth, float viewHeight, float top)
      {
         if (viewWidth > 0.0f && viewHeight > 0.0f)
         {
            mViewWidth = viewWidth;
            mViewHeight = viewHeight;
         }
         mTop = top;
         layOut();
      }

      void PianoRoll::layOut()
      {
         Layout next;
         const float canvas = mViewHeight - mTop;
         next.full = canvas < kFullBelow;
         const float height = next.full ? mViewHeight
                                        : std::clamp(std::round(mHeightFraction * canvas), kLeastPanel, canvas - kLeastCanvas);
         next.panel = { 0.0f, mViewHeight - height, mViewWidth, height };
         float y = next.panel.y;
         next.header = { 0.0f, y, mViewWidth, kHeaderHeight };
         y += kHeaderHeight;
         const float keys = std::min(kKeysWidth, 0.25f * mViewWidth);
         const float across = std::max(1.0f, mViewWidth - keys);
         next.ruler = { keys, y, across, kRulerHeight };
         y += kRulerHeight;
         const float velocity = height < 340.0f ? kSmallVelocityHeight : kVelocityHeight;
         const float rows = std::max(1.0f, mViewHeight - velocity - y);
         next.keys = { 0.0f, y, keys, rows };
         next.grid = { keys, y, across, rows };
         next.velocity = { keys, y + rows, across, velocity };

         // The buttons from the right; on a narrow screen those with a key or a menu entry of their own go first.
         constexpr Button kDropped[] = { Button::Scale, Button::Edit, Button::View };
         bool shown[static_cast<size_t>(Button::Count)];
         std::fill(std::begin(shown), std::end(shown), true);
         float wanted = kLeastTitle;
         for (const float width : kButtonWidths)
            wanted += width + kButtonInset;
         for (const Button button : kDropped)
         {
            if (wanted <= mViewWidth)
               break;
            shown[static_cast<size_t>(button)] = false;
            wanted -= kButtonWidths[static_cast<size_t>(button)] + kButtonInset;
         }
         float right = mViewWidth;
         for (size_t i = next.buttons.size(); i-- > 0;)
         {
            if (!shown[i])
               continue;
            right -= kButtonWidths[i];
            next.buttons[i] = { right, next.header.y, kButtonWidths[i], kHeaderHeight };
            right -= kButtonInset;
         }

         mLayout = next;
         mAxis.left = next.grid.x;
         mAxis.width = next.grid.w;
         clampView();
      }

      double PianoRoll::lastBeat() const
      {
         double last = mScene.clip ? mScene.clip->length : kDefaultClipBeats;
         if (mScene.clip && !notes().empty())
            last = std::max(last, notes().back().start + mScene.clip->maxNoteLength);
         return std::min(last + kBeatsAfterEnd, kMaxClipBeats);
      }

      double PianoRoll::minPxPerBeat() const
      {
         return std::min(static_cast<double>(kLeastPxPerBeat), static_cast<double>(mLayout.grid.w) / lastBeat());
      }

      void PianoRoll::clampView()
      {
         constexpr double kMostPxPerBeat = 640.0;
         constexpr float kMostRow = 32.0f;
         mAxis.pxPerBeat = std::clamp(mAxis.pxPerBeat, minPxPerBeat(), kMostPxPerBeat);
         mAxis.clampTo(lastBeat());
         const float least = std::max(kLeastRow, mLayout.grid.h / static_cast<float>(kPitches));
         mRowHeight = std::clamp(mRowHeight, least, std::max(least, kMostRow));
         const float rows = mLayout.grid.h / mRowHeight;
         mTopPitch = std::clamp(mTopPitch, std::min(rows, static_cast<float>(kPitches)), static_cast<float>(kPitches));
      }

      void PianoRoll::showBeat(double beat)
      {
         const double margin = 0.1 * mAxis.shownBeats();
         if (beat < mAxis.firstBeat || beat > mAxis.lastBeat() - margin)
            mAxis.firstBeat = beat - margin;
         clampView();
      }

      void PianoRoll::showPitch(int pitch)
      {
         const float rows = mLayout.grid.h / mRowHeight;
         const float low = static_cast<float>(pitch);
         if (low + 1.0f > mTopPitch)
            mTopPitch = low + 2.0f;
         else if (low < mTopPitch - rows)
            mTopPitch = low + rows - 1.0f;
         clampView();
      }

      void PianoRoll::showAll()
      {
         mAxis.firstBeat = 0.0;
         mAxis.pxPerBeat = static_cast<double>(mLayout.grid.w) / std::max(mScene.clip->length, kMinClipBeats);
         int low = 127;
         int high = 0;
         for (const ClipNote& note : notes())
         {
            low = std::min<int>(low, note.pitch);
            high = std::max<int>(high, note.pitch);
         }
         if (notes().empty())
            low = high = 60;
         const float pitches = static_cast<float>(std::max(high - low + 3, 14));
         mRowHeight = std::min(mLayout.grid.h / pitches, 20.0f);
         clampView();
         mTopPitch = 0.5f * static_cast<float>(low + high + 1) + 0.5f * mLayout.grid.h / mRowHeight;
         clampView();
      }

      void PianoRoll::open(int moduleId, const Scene& scene)
      {
         if (!scene.clip)
            return;
         if (moduleId != mModuleId)
         {
            close();
            mScene = scene;
            setSelection({});
            mCursorBeat = 0.0;
            mCursorPitch = notes().empty() ? 60 : notes().front().pitch;
            mRowHeight = 14.0f;
            mModuleId = moduleId;
            layOut();
            // Four bars, or all of a shorter clip, around the middle of its notes.
            mAxis.firstBeat = 0.0;
            mAxis.pxPerBeat = static_cast<double>(mLayout.grid.w) / std::clamp(scene.clip->length, kBeatsPerMeasure, 4.0 * kBeatsPerMeasure);
            int low = 127;
            int high = 0;
            for (const ClipNote& note : notes())
            {
               low = std::min<int>(low, note.pitch);
               high = std::max<int>(high, note.pitch);
            }
            const float middle = notes().empty() ? 60.0f : 0.5f * static_cast<float>(low + high + 1);
            mTopPitch = middle + 0.5f * mLayout.grid.h / mRowHeight;
            clampView();
         }
         mFocused = true;
         announce("Editing " + mScene.title + ", " + std::to_string(notes().size()) + (notes().size() == 1 ? " note" : " notes"));
      }

      void PianoRoll::close()
      {
         cancelGesture();
         mMenu = Menu::None;
         mModuleId = -1;
         mFocused = false;
         mScene = {};
         mSelected.clear();
         mSelectedFlag.clear();
      }

      void PianoRoll::setFocus(bool focus)
      {
         mFocused = focus && isOpen();
         if (!mFocused)
            mMenu = Menu::None;
      }

      void PianoRoll::sync(Scene scene)
      {
         if (!isOpen() || !scene.clip)
            return;
         const bool changed = scene.clip != mScene.clip;
         std::vector<ClipNote> wanted;
         if (changed)
         {
            for (const int index : mSelected)
               wanted.push_back(notes()[static_cast<size_t>(index)]);
            if (mGesture == Gesture::Velocity)
               cancelGesture(); // its notes have other places now
            mHoverNote = -1;
            mLastNudge = Nudge::None;
            mBoxBase.clear();
         }
         mScene = std::move(scene);
         if (changed)
            selectNotes(std::move(wanted));
         clampView();
      }

      // --- Geometry ------------------------------------------------------------------------------

      int PianoRoll::pitchAt(float y) const
      {
         return std::clamp(static_cast<int>(std::floor(mTopPitch - (y - mLayout.grid.y) / mRowHeight)), 0, kPitches - 1);
      }

      PianoRoll::Rect PianoRoll::noteRect(const ClipNote& note) const
      {
         const float x = mAxis.xOf(note.start);
         return { x, yOf(note.pitch), std::max(kMinNoteWidth, mAxis.xOf(note.end()) - x), mRowHeight };
      }

      int PianoRoll::noteAt(float x, float y) const
      {
         if (!mLayout.grid.contains(x, y))
            return -1;
         const double beat = mAxis.beatAt(x);
         const int pitch = pitchAt(y);
         const double slack = static_cast<double>(kMinNoteWidth) / mAxis.pxPerBeat;
         int found = -1;
         // Later notes are drawn over earlier ones, and selected ones over the rest.
         const auto& all = notes();
         for (size_t i = firstClipNoteFrom(*mScene.clip, beat - mScene.clip->maxNoteLength - slack); i < all.size(); ++i)
         {
            if (all[i].start > beat)
               break;
            const int index = static_cast<int>(i);
            if (all[i].pitch == pitch && noteRect(all[i]).contains(x, y) &&
                (found < 0 || isSelected(index) || !isSelected(found)))
               found = index;
         }
         return found;
      }

      float PianoRoll::velocityY(float velocity) const
      {
         constexpr float kPad = 5.0f;
         return mLayout.velocity.y + kPad + (1.0f - velocity) * (mLayout.velocity.h - 2.0f * kPad);
      }

      // --- Selection -----------------------------------------------------------------------------

      void PianoRoll::setSelection(std::vector<int> indices)
      {
         std::sort(indices.begin(), indices.end());
         indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
         mSelected = std::move(indices);
         mSelectedFlag.assign(notes().size(), 0);
         for (const int index : mSelected)
            mSelectedFlag[static_cast<size_t>(index)] = 1;
      }

      void PianoRoll::selectNotes(std::vector<ClipNote> wanted)
      {
         std::vector<int> found;
         std::stable_sort(wanted.begin(), wanted.end(), noteOrder);
         std::vector<uint8_t> taken(notes().size(), 0);
         for (const ClipNote& note : wanted)
         {
            for (size_t i = firstClipNoteFrom(*mScene.clip, note.start); i < notes().size() && notes()[i].start == note.start; ++i)
            {
               if (taken[i] || !sameNote(notes()[i], note))
                  continue;
               taken[i] = 1;
               found.push_back(static_cast<int>(i));
               break;
            }
         }
         setSelection(std::move(found));
      }

      void PianoRoll::selectAll()
      {
         std::vector<int> all(notes().size());
         for (size_t i = 0; i < all.size(); ++i)
            all[i] = static_cast<int>(i);
         setSelection(std::move(all));
         announceSelection("Selected");
      }

      NoteClip PianoRoll::selectedNotes(double& start) const
      {
         NoteClip picked;
         start = mSelected.empty() ? 0.0 : notes()[static_cast<size_t>(mSelected.front())].start; // sorted by start
         for (const int index : mSelected)
         {
            ClipNote note = notes()[static_cast<size_t>(index)];
            note.start -= start;
            if (note.expression >= 0)
            {
               picked.expressions.push_back(mScene.clip->expressions[static_cast<size_t>(note.expression)]);
               note.expression = static_cast<int16_t>(picked.expressions.size() - 1);
            }
            picked.notes.push_back(note);
         }
         return picked;
      }

      double PianoRoll::selectionSpan() const
      {
         double start = 0.0;
         double length = 0.0;
         for (const ClipNote& note : selectedNotes(start).notes)
            length = std::max(length, note.end());
         // A bar played on the beat stays a bar, though its last note ends before the bar does.
         double unit = grid() > 0.0 ? grid() : length;
         for (const double whole : { 1.0, 2.0, kBeatsPerMeasure })
         {
            if (whole <= length + kBeatSlack)
               unit = std::max(unit, whole);
         }
         return unit > 0.0 ? std::ceil(length / unit - 1e-6) * unit : 1.0;
      }

      // --- Edits ---------------------------------------------------------------------------------

      void PianoRoll::commit(NoteClip next, const std::vector<int>& selected, bool merge)
      {
         mLastNudge = Nudge::None;
         NoteClip picked;
         for (const int index : selected)
         {
            picked.notes.push_back(next.notes[static_cast<size_t>(index)]);
            picked.notes.back().expression = -1;
         }
         normalizeNoteClip(picked);
         if (auto now = mHost.editClip(std::move(next), merge))
            mScene.clip = std::move(now);
         mHoverNote = -1;
         selectNotes(std::move(picked.notes));
         clampView();
      }

      bool PianoRoll::hasRoomFor(size_t more)
      {
         if (notes().size() + more <= kMaxClipNotes)
            return true;
         mHost.notice("A clip holds " + std::to_string(kMaxClipNotes) + " notes: nothing was added");
         return false;
      }

      void PianoRoll::insert(const NoteClip& added, double at)
      {
         if (added.notes.empty() || !hasRoomFor(added.notes.size()))
            return;
         NoteClip next = *mScene.clip;
         std::vector<int> selected;
         const auto offset = static_cast<int16_t>(next.expressions.size());
         for (ClipNote note : added.notes)
         {
            note.start += at;
            if (note.start > kMaxClipBeats - kMinClipNoteBeats)
               break; // sorted: the rest starts past the last beat, too
            if (note.expression >= 0)
               note.expression = static_cast<int16_t>(note.expression + offset);
            selected.push_back(static_cast<int>(next.notes.size()));
            next.notes.push_back(note);
         }
         next.expressions.insert(next.expressions.end(), added.expressions.begin(), added.expressions.end());
         commit(std::move(next), selected);
      }

      void PianoRoll::deleteSelection()
      {
         if (mSelected.empty())
            return;
         const size_t count = mSelected.size();
         NoteClip next = *mScene.clip;
         size_t kept = 0;
         for (size_t i = 0; i < next.notes.size(); ++i)
         {
            if (mSelectedFlag[i] == 0)
               next.notes[kept++] = next.notes[i];
         }
         next.notes.resize(kept);
         commit(std::move(next), {});
         announce("Deleted " + std::to_string(count) + (count == 1 ? " note" : " notes"));
      }

      void PianoRoll::duplicateSelection()
      {
         if (mSelected.empty())
            return;
         double start = 0.0;
         const NoteClip picked = selectedNotes(start);
         insert(picked, start + selectionSpan());
         if (!mSelected.empty())
            showBeat(notes()[static_cast<size_t>(mSelected.front())].start);
         announceSelection("Duplicated");
      }

      std::string PianoRoll::copyText()
      {
         if (!isOpen() || mSelected.empty())
            return {};
         double start = 0.0;
         NoteClip picked = selectedNotes(start);
         picked.length = selectionSpan();
         normalizeNoteClip(picked);
         mCopied = noteClipToText(picked);
         // A paste right after goes behind the notes, not on top of them.
         mCursorBeat = std::min(start + picked.length, kMaxClipBeats);
         mCursorPitch = notes()[static_cast<size_t>(mSelected.front())].pitch;
         announceSelection("Copied");
         return mCopied;
      }

      bool PianoRoll::pasteText(const std::string& text)
      {
         NoteClip pasted;
         if (!isOpen() || !noteClipFromText(text, pasted) || pasted.notes.empty())
            return false;
         const double at = floorBeat(mCursorBeat, grid());
         insert(pasted, at);
         mCursorBeat = std::min(at + pasted.length, kMaxClipBeats);
         showBeat(at);
         announceSelection("Pasted");
         return true;
      }

      int PianoRoll::nearestInScale(int pitch, int direction) const
      {
         pitch = std::clamp(pitch, 0, kPitches - 1);
         const auto holds = [&](int candidate)
         {
            return candidate >= 0 && candidate < kPitches && ((mScene.scalePitches >> (candidate % 12)) & 1) != 0;
         };
         for (int away = 0; away < 12; ++away)
         {
            if (direction >= 0 && holds(pitch + away))
               return pitch + away;
            if (direction <= 0 && holds(pitch - away))
               return pitch - away;
         }
         return pitch;
      }

      ClipNote PianoRoll::changedBy(const ClipNote& note, double beats, int pitches, double longer) const
      {
         ClipNote changed = note;
         changed.start = std::max(0.0, note.start + beats);
         if (pitches != 0)
            changed.pitch = static_cast<int16_t>(inScale(note.pitch + pitches, mGesture == Gesture::Move ? 0 : pitches));
         if (longer != 0.0)
         {
            const double least = std::min(note.length, grid() > 0.0 ? grid() : 1.0 / 32.0);
            changed.length = std::max(least, note.length + longer);
         }
         return changed;
      }

      void PianoRoll::limitMove(double& beats, int& pitches) const
      {
         if (mSelected.empty())
            return;
         int low = 127;
         int high = 0;
         for (const int index : mSelected)
         {
            low = std::min<int>(low, notes()[static_cast<size_t>(index)].pitch);
            high = std::max<int>(high, notes()[static_cast<size_t>(index)].pitch);
         }
         const double first = notes()[static_cast<size_t>(mSelected.front())].start;
         const double last = notes()[static_cast<size_t>(mSelected.back())].start;
         beats = std::clamp(beats, -first, std::max(-first, kMaxClipBeats - 1.0 - last));
         pitches = std::clamp(pitches, -low, kPitches - 1 - high);
      }

      void PianoRoll::moveSelection(double beats, int pitches, bool merge)
      {
         limitMove(beats, pitches);
         if (mSelected.empty() || (beats == 0.0 && pitches == 0))
            return;
         NoteClip next = *mScene.clip;
         const std::vector<int> selected = mSelected;
         for (const int index : selected)
            next.notes[static_cast<size_t>(index)] = changedBy(next.notes[static_cast<size_t>(index)], beats, pitches, 0.0);
         commit(std::move(next), selected, merge);
      }

      void PianoRoll::resizeSelection(double beats, bool merge)
      {
         if (mSelected.empty() || beats == 0.0)
            return;
         NoteClip next = *mScene.clip;
         const std::vector<int> selected = mSelected;
         for (const int index : selected)
            next.notes[static_cast<size_t>(index)] = changedBy(next.notes[static_cast<size_t>(index)], 0.0, 0, beats);
         mNewLength = next.notes[static_cast<size_t>(selected.front())].length;
         commit(std::move(next), selected, merge);
      }

      void PianoRoll::changeVelocity(float by, bool merge)
      {
         if (mSelected.empty())
            return;
         NoteClip next = *mScene.clip;
         const std::vector<int> selected = mSelected;
         for (const int index : selected)
         {
            float& velocity = next.notes[static_cast<size_t>(index)].velocity;
            velocity = std::clamp(velocity + by, kLeastVelocity, 1.0f);
         }
         mNewVelocity = next.notes[static_cast<size_t>(selected.front())].velocity;
         commit(std::move(next), selected, merge);
      }

      void PianoRoll::moveIntoScale()
      {
         if (mSelected.empty() || mScene.scalePitches == 0)
            return;
         NoteClip next = *mScene.clip;
         const std::vector<int> selected = mSelected;
         for (const int index : selected)
         {
            ClipNote& note = next.notes[static_cast<size_t>(index)];
            note.pitch = static_cast<int16_t>(nearestInScale(note.pitch, 0));
         }
         commit(std::move(next), selected);
         announceSelection("Moved into scale:");
      }

      void PianoRoll::setClipLength(double beats)
      {
         NoteClip next = *mScene.clip;
         next.length = std::clamp(beats, kMinClipBeats, kMaxClipBeats);
         if (next.length == mScene.clip->length)
            return;
         commit(std::move(next), std::vector<int>(mSelected));
         announce("The clip is " + beatsName(mScene.clip->length) + " long");
      }

      void PianoRoll::setTool(Tool tool)
      {
         mTool = tool;
         announce(tool == Tool::Draw ? "Draw" : "Select");
      }

      void PianoRoll::setSnap(int index)
      {
         mSnap = std::clamp(index, 0, kBeatSnapCount - 1);
         mNewLength = 0.0;
         announce(std::string("Snap ") + kBeatSnaps[mSnap].label);
      }

      // --- Cursor --------------------------------------------------------------------------------

      int PianoRoll::noteAtCursor() const
      {
         int found = -1;
         for (size_t i = firstClipNoteFrom(*mScene.clip, mCursorBeat - mScene.clip->maxNoteLength); i < notes().size(); ++i)
         {
            const ClipNote& note = notes()[i];
            if (note.start > mCursorBeat + 1e-6)
               break;
            if (note.pitch == mCursorPitch && note.end() > mCursorBeat + 1e-6)
               found = static_cast<int>(i);
         }
         return found;
      }

      void PianoRoll::moveCursor(double beat, int pitch, bool heard)
      {
         const bool newPitch = pitch != mCursorPitch;
         mCursorBeat = std::clamp(beat, 0.0, kMaxClipBeats - 1.0);
         mCursorPitch = std::clamp(pitch, 0, kPitches - 1);
         showBeat(mCursorBeat);
         showPitch(mCursorPitch);
         const int at = noteAtCursor();
         if (heard && mHearNotes && (newPitch || at >= 0))
            mHost.hearNote(mCursorPitch, at >= 0 ? notes()[static_cast<size_t>(at)].velocity : mNewVelocity, false);
         announceCursor();
      }

      void PianoRoll::jumpToNote(int direction)
      {
         ClipNote here;
         here.start = mCursorBeat;
         here.pitch = static_cast<int16_t>(mCursorPitch);
         const auto& all = notes();
         const auto next = direction > 0 ? std::upper_bound(all.begin(), all.end(), here, noteOrder)
                                         : std::lower_bound(all.begin(), all.end(), here, noteOrder);
         if (direction > 0 ? next == all.end() : next == all.begin())
         {
            announce(direction > 0 ? "No more notes" : "No notes before this");
            return;
         }
         const ClipNote& note = direction > 0 ? *next : *(next - 1);
         moveCursor(note.start, note.pitch, true);
      }

      void PianoRoll::enterAtCursor()
      {
         const int at = noteAtCursor();
         if (at >= 0)
         {
            std::vector<int> selected = mSelected;
            const auto it = std::find(selected.begin(), selected.end(), at);
            const bool on = it == selected.end();
            if (on)
               selected.push_back(at);
            else
               selected.erase(it);
            setSelection(std::move(selected));
            announce((on ? "Selected " : "Deselected ") + noteText(notes()[static_cast<size_t>(at)]));
            return;
         }
         if (!hasRoomFor(1))
            return;
         ClipNote note;
         note.start = mCursorBeat;
         note.pitch = static_cast<int16_t>(inScale(mCursorPitch, 0));
         note.length = mNewLength > 0.0 ? mNewLength : (grid() > 0.0 ? grid() : 0.25);
         note.velocity = mNewVelocity;
         NoteClip next = *mScene.clip;
         next.notes.push_back(note);
         commit(std::move(next), {});
         mCursorPitch = note.pitch;
         if (mHearNotes)
            mHost.hearNote(note.pitch, note.velocity, false);
         announce("Added " + noteText(note));
      }

      void PianoRoll::announce(std::string text)
      {
         mAnnouncement = std::move(text);
         ++mAnnouncements;
      }

      void PianoRoll::announceCursor()
      {
         const int at = noteAtCursor();
         if (at < 0)
            announce(midiPitchName(mCursorPitch) + ", " + placeName(mCursorBeat));
         else
            announce(noteText(notes()[static_cast<size_t>(at)]) + (isSelected(at) ? ", selected" : ""));
      }

      void PianoRoll::announceSelection(const char* did)
      {
         if (mSelected.size() == 1)
            announce(std::string(did) + " " + noteText(notes()[static_cast<size_t>(mSelected.front())]));
         else
            announce(std::string(did) + " " + std::to_string(mSelected.size()) + " notes");
      }

      std::string PianoRoll::stateJson() const
      {
         std::ostringstream out;
         out.precision(9);
         if (!isOpen())
         {
            out << "{\"open\":false,\"announcement\":\"\",\"announcements\":" << mAnnouncements << "}";
            return out.str();
         }
         const auto rect = [&](const Rect& r)
         {
            out << "[" << r.x << "," << r.y << "," << r.w << "," << r.h << "]";
         };
         const auto text = [&](const std::string& value)
         {
            out << '"';
            for (const char c : value)
            {
               if (c == '"' || c == '\\')
                  out << '\\' << c;
               else if (static_cast<unsigned char>(c) >= 0x20)
                  out << c;
            }
            out << '"';
         };
         out << "{\"open\":true,\"moduleId\":" << mModuleId << ",\"focused\":" << (mFocused ? "true" : "false")
             << ",\"full\":" << (mLayout.full ? "true" : "false") << ",\"tool\":\"" << (mTool == Tool::Draw ? "draw" : "select")
             << "\",\"snap\":\"" << kBeatSnaps[mSnap].label << "\",\"notes\":" << notes().size()
             << ",\"selected\":" << mSelected.size() << ",\"firstBeat\":" << mAxis.firstBeat
             << ",\"pxPerBeat\":" << mAxis.pxPerBeat << ",\"topPitch\":" << mTopPitch << ",\"rowHeight\":" << mRowHeight
             << ",\"cursorBeat\":" << mCursorBeat << ",\"cursorPitch\":" << mCursorPitch << ",\"playhead\":" << mScene.playhead
             << ",\"panel\":";
         rect(mLayout.panel);
         out << ",\"grid\":";
         rect(mLayout.grid);
         out << ",\"keys\":";
         rect(mLayout.keys);
         out << ",\"ruler\":";
         rect(mLayout.ruler);
         out << ",\"velocity\":";
         rect(mLayout.velocity);
         static const char* const kNames[] = { "draw", "select", "snap", "scale", "edit", "view", "close" };
         out << ",\"buttons\":{";
         for (size_t i = 0; i < mLayout.buttons.size(); ++i)
         {
            out << (i ? "," : "") << "\"" << kNames[i] << "\":";
            rect(mLayout.buttons[i]);
         }
         out << "},\"menu\":[";
         const auto items = menuItems();
         for (size_t i = 0; i < items.size(); ++i)
         {
            out << (i ? "," : "");
            text(items[i]);
         }
         out << "],\"announcement\":";
         text(mAnnouncement);
         out << ",\"announcements\":" << mAnnouncements << "}";
         return out.str();
      }

   } // namespace wasm
} // namespace bespoke
