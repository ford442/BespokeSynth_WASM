/**
 * BespokeSynth WASM - Piano roll: the editor of a note clip
 *
 * Docked at the bottom of the canvas (all of it on a small screen). The class holds what the user
 * sees and does - view, tool, selection, the gesture under way - and no notes of its own: every call
 * is preceded by sync(), which hands it the clip as it is now, and every edit goes out through
 * Host::editClip as a whole new clip. A drag shows its result while it lasts and edits the clip once,
 * on release, so it is one undo step and the engine takes over one clip.
 *
 * Drawing (PianoRollRender.cpp) and hit tests (PianoRollInput.cpp) read the same layout() and the
 * same noteRect().
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BeatGrid.h"
#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/NoteClipTiming.h"
#include "BespokeWasm/Renderer2D.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      class PianoRoll
      {
      public:
         /** Another clip, drawn faintly where it sounds against this one. */
         struct Ghost
         {
            std::shared_ptr<const NoteClip> clip;
            ClipRegion region;
            int transpose = 0;
         };

         /** What surrounds the editor; the canvas renews it before every call. */
         struct Scene
         {
            std::shared_ptr<const NoteClip> clip;
            ClipRegion region; // the part that plays
            std::string title;
            std::string scaleName; // "C Minor"; empty when the patch has no scale to show
            uint16_t scalePitches = 0; // bit n: pitch class n is in the scale; 0: no scale
            int scaleRoot = 0;
            double playhead = -1.0; // clip beats; below 0 there is none
            bool recording = false;
            std::vector<Ghost> ghosts; // for render() only
         };

         class Host
         {
         public:
            virtual ~Host() = default;
            /**
             * Makes `clip` the notes of the module, as one undo step; with `merge`, as part of the one
             * before it when that was moments ago (a held arrow key). Returns the clip as it is now.
             */
            virtual std::shared_ptr<const NoteClip> editClip(NoteClip clip, bool merge) = 0;
            /** Plays one note, instead of the one before: until hearNothing() when `held`, else briefly. */
            virtual void hearNote(int pitch, float velocity, bool held) = 0;
            virtual void hearNothing() = 0;
            /** Something the user should know (a toast). */
            virtual void notice(const std::string& text) = 0;
         };

         enum class Tool
         {
            Draw,
            Select
         };

         struct Rect
         {
            float x = 0.0f;
            float y = 0.0f;
            float w = 0.0f;
            float h = 0.0f;
            bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
         };

         enum class Button : int
         {
            Draw,
            Select,
            Snap,
            Scale,
            Edit,
            View,
            Close,
            Count
         };

         struct Layout
         {
            Rect panel; // everything below, and the splitter on its top edge
            Rect header;
            Rect ruler;
            Rect keys;
            Rect grid;
            Rect velocity; // under the grid, same x axis
            std::array<Rect, static_cast<size_t>(Button::Count)> buttons; // empty: no room
            bool full = false; // covers the whole canvas
         };

         enum class Menu
         {
            None,
            Snap,
            Edit,
            View
         };

         explicit PianoRoll(Host& host)
         : mHost(host)
         {
         }

         bool isOpen() const { return mModuleId >= 0; }
         int moduleId() const { return mModuleId; }
         /** Shows the clip of `moduleId`: its first bars, centred on its notes. */
         void open(int moduleId, const Scene& scene);
         void close();
         /** It gets the keyboard, and the clipboard commands. */
         bool hasFocus() const { return isOpen() && mFocused; }
         void setFocus(bool focus);

         /** The canvas it is docked in, and where that starts under the title bar. */
         void setView(float viewWidth, float viewHeight, float top);
         const Layout& layout() const { return mLayout; }
         /** The point belongs to the editor or its open menu. */
         bool contains(float x, float y) const
         {
            return isOpen() && (mLayout.panel.contains(x, y) || (mMenu != Menu::None && menuRect().contains(x, y)));
         }
         /** The surroundings as they are now. The selection follows the notes into a changed clip. */
         void sync(Scene scene);

         // --- Pointer, wheel, keys (PianoRollInput.cpp) -------------------------------------------
         /** modifiers: 1 shift, 2 alt, 4 ctrl, 8 meta. */
         void pointerDown(float x, float y, int button, int modifiers);
         void pointerMove(float x, float y);
         void pointerUp(float x, float y);
         /** Drops the gesture; the clip was not touched yet. */
         void cancelGesture();
         bool gestureActive() const { return mGesture != Gesture::None; }
         void wheel(float deltaX, float deltaY, float x, float y, int modifiers);
         /** Two fingers: zoom each axis by its factor about (x, y), then scroll by (dx, dy). */
         void pinch(float factorX, float factorY, float x, float y, float dx, float dy);
         void longPress(float x, float y);
         /** False when the key means nothing here (Space, for one, stays the transport's). */
         bool key(int keyCode, int modifiers);

         // --- Commands (PianoRoll.cpp) ------------------------------------------------------------
         void selectAll();
         void deleteSelection();
         void duplicateSelection();
         /** The selected notes as a clip that starts at 0, in the text form of NoteClip.h; "" without any. */
         std::string copyText();
         /** Adds the notes of such a text at the cursor. False when it is not one. */
         bool pasteText(const std::string& text);
         void moveSelection(double beats, int pitches, bool merge);
         void resizeSelection(double beats, bool merge);
         void changeVelocity(float by, bool merge);
         /** Moves the selected notes to the nearest pitch of the scale. */
         void moveIntoScale();
         void setClipLength(double beats);
         void showAll();

         Menu openMenu() const { return mMenu; }
         /** Labels of the open menu; a leading "* " marks what is on. */
         std::vector<std::string> menuItems() const;
         bool runMenuItem(const std::string& label);

         Tool tool() const { return mTool; }
         void setTool(Tool tool);
         int snap() const { return mSnap; }
         void setSnap(int index);
         double grid() const { return kBeatSnaps[mSnap].beats; }
         /** Indices of the selected notes in the clip, ascending. */
         const std::vector<int>& selection() const { return mSelected; }
         double cursorBeat() const { return mCursorBeat; }
         int cursorPitch() const { return mCursorPitch; }
         const BeatAxis& axis() const { return mAxis; }
         float rowHeight() const { return mRowHeight; }

         // --- Geometry shared by drawing and hit tests --------------------------------------------
         /** Top of the row of `pitch`. */
         float yOf(int pitch) const { return mLayout.grid.y + (mTopPitch - static_cast<float>(pitch + 1)) * mRowHeight; }
         int pitchAt(float y) const;
         /** Where a note is drawn: at least kMinNoteWidth wide. */
         Rect noteRect(const ClipNote& note) const;
         /** The topmost drawn note under a point of the grid, or -1. */
         int noteAt(float x, float y) const;
         /** Top of the bar a note has in the velocity lane. */
         float velocityY(float velocity) const;

         void render(Renderer2D& renderer);

         /** What a screen reader is told after a key: the note or the place under the cursor. */
         const std::string& announcement() const { return mAnnouncement; }
         /** Its state, for the host (announcements) and tests. */
         std::string stateJson() const;

         /** Notes the last render() drew, and those it left out because others cover them. */
         int notesDrawn() const { return mNotesDrawn; }
         int notesCovered() const { return mNotesCovered; }

         static constexpr float kMinNoteWidth = 2.0f;

      private:
         enum class Gesture
         {
            None,
            Press, // on a note: a move or a resize once the pointer has moved
            Move,
            Resize,
            Draw, // a new note, still being made
            Box,
            Velocity,
            Keys, // playing the keyboard at the left
            ClipEnd,
            Splitter,
            Pan,
            Swallow // a press that only closed something
         };

         void layOut();
         void clampView();
         double lastBeat() const;
         double minPxPerBeat() const;
         void showBeat(double beat);
         void showPitch(int pitch);

         const std::vector<ClipNote>& notes() const { return mScene.clip->notes; }
         bool isSelected(int index) const { return mSelectedFlag[static_cast<size_t>(index)] != 0; }
         void setSelection(std::vector<int> indices);
         void selectOnly(int index) { setSelection({ index }); }
         /** Selects the notes of the clip equal to `wanted` (which are in normal form). */
         void selectNotes(std::vector<ClipNote> wanted);
         /** Sends `next` out; the notes at `selected` of it are the selection afterwards. */
         void commit(NoteClip next, const std::vector<int>& selected, bool merge = false);
         bool hasRoomFor(size_t more);
         /** Adds `added` (times in beats from `at`) and selects them. */
         void insert(const NoteClip& added, double at);
         NoteClip selectedNotes(double& start) const;
         /** How far after `start` a copy of the selection goes: its length in whole steps, beats or bars. */
         double selectionSpan() const;

         /** `note` as the gesture under way leaves it. */
         ClipNote moved(const ClipNote& note) const;
         ClipNote changedBy(const ClipNote& note, double beats, int pitches, double longer) const;
         void limitMove(double& beats, int& pitches) const;
         /** The nearest pitch of the scale; upwards or downwards only when `direction` is not 0. */
         int nearestInScale(int pitch, int direction) const;
         /** That, when Snap to scale is on. */
         int inScale(int pitch, int direction) const { return mSnapToScale ? nearestInScale(pitch, direction) : pitch; }

         void beginGesture(Gesture gesture, float x, float y);
         void updateGesture(float x, float y);
         void finishGesture();
         void pressGrid(float x, float y, int modifiers);
         void pressHeader(float x, float y);
         void updateBox();
         float velocityAt(float y) const;
         void pressVelocity(float x, float y);
         void paintVelocity(float fromX, float fromY, float x, float y);
         void scrollAtEdges(float x, float y);
         void updateHover(float x, float y);
         void hear(int pitch, float velocity);
         void hush();

         void openMenuAt(Menu menu, float x, float y);
         struct MenuShape
         {
            Rect rect;
            int rows = 1; // per column
            float columnWidth = 0.0f;
            float rowHeight = 0.0f;
         };
         MenuShape menuShape() const;
         Rect menuRect() const { return menuShape().rect; }
         Rect menuRowRect(const MenuShape& shape, int row) const;
         int menuRowAt(float x, float y) const;
         void runMenuRow(int row);
         bool menuKey(int keyCode);

         void moveCursor(double beat, int pitch, bool heard);
         void jumpToNote(int direction);
         /** Arrow keys on the selection, else on the note under the cursor. */
         enum class Nudge
         {
            None,
            Move,
            Resize,
            Velocity
         };
         void nudge(Nudge kind, double beats, int pitches);
         void enterAtCursor();
         /** The note that sounds at the cursor's beat and pitch, or -1. */
         int noteAtCursor() const;
         void announceCursor();
         void announceSelection(const char* did);
         void announce(std::string text);

         void renderHeader(Renderer2D& renderer) const;
         void renderRows(Renderer2D& renderer) const;
         void renderBeatLines(Renderer2D& renderer, const Rect& area) const;
         void renderOutside(Renderer2D& renderer, const Rect& area) const;
         void renderGhosts(Renderer2D& renderer);
         void renderNotes(Renderer2D& renderer);
         void renderNote(Renderer2D& renderer, const ClipNote& note, bool selected, bool hovered) const;
         /** Whether the notes drawn so far leave none of this rect's pixels to it. */
         bool covered(const Rect& rect, int pitch);
         void renderCursor(Renderer2D& renderer) const;
         void renderPlayhead(Renderer2D& renderer, const Rect& area) const;
         void renderRuler(Renderer2D& renderer) const;
         void renderKeys(Renderer2D& renderer) const;
         void renderVelocity(Renderer2D& renderer) const;
         void renderMenu(Renderer2D& renderer) const;

         Host& mHost;
         int mModuleId = -1;
         bool mFocused = false;
         Scene mScene;

         // View
         float mViewWidth = 1280.0f;
         float mViewHeight = 720.0f;
         float mTop = 0.0f;
         float mHeightFraction = 0.55f; // of the canvas, by the splitter
         Layout mLayout;
         BeatAxis mAxis;
         float mTopPitch = 84.0f; // the pitch whose lower edge is the grid's top
         float mRowHeight = 14.0f;

         // Settings, kept while the app is open
         Tool mTool = Tool::Draw;
         int mSnap = kDefaultBeatSnap;
         bool mShowScale = true;
         bool mSnapToScale = false;
         bool mShowGhosts = true;
         bool mHearNotes = true;
         double mNewLength = 0.0; // of the last note drawn or resized; 0: one grid step
         float mNewVelocity = 0.8f;

         // Selection and cursor
         std::vector<int> mSelected;
         std::vector<uint8_t> mSelectedFlag; // by note
         double mCursorBeat = 0.0;
         int mCursorPitch = 60;
         Nudge mLastNudge = Nudge::None; // the last edit was one: the next of its kind joins its undo step
         std::string mCopied; // for the menu's Paste; the clipboard events carry the same text

         // Gesture
         Gesture mGesture = Gesture::None;
         float mStartX = 0.0f, mStartY = 0.0f;
         float mLastX = 0.0f, mLastY = 0.0f;
         double mStartBeat = 0.0;
         float mStartRow = 0.0f; // pitches from 0, with a fraction
         double mNowBeat = 0.0;
         float mNowRow = 0.0f;
         bool mMoved = false;
         bool mOnEdge = false; // the press was on a note's right edge
         bool mWasSelected = false;
         ClipNote mAnchor; // the note under the press, or the one being drawn
         double mMoveBeats = 0.0;
         int mMovePitches = 0;
         double mLonger = 0.0;
         double mNewEnd = 0.0; // of the clip
         std::vector<int> mBoxBase; // a Shift box adds to this
         std::vector<std::pair<int, float>> mVelocities; // note and its new velocity, by note
         bool mVelocityRelative = false; // all selected notes move by the same amount
         bool mVelocityOfSelected = false; // only those are painted
         int mHeard = -1;
         int mHoverNote = -1;
         bool mHoverEdge = false;

         Menu mMenu = Menu::None;
         float mMenuX = 0.0f, mMenuY = 0.0f;
         int mMenuRow = 0;

         std::string mAnnouncement;
         uint32_t mAnnouncements = 0;
         int mNotesDrawn = 0;
         int mNotesCovered = 0;
         std::array<float, 128> mCoveredTo{}; // per pitch, while drawing
      };

      /** "C4" for 60. */
      std::string midiPitchName(int pitch);

   } // namespace wasm
} // namespace bespoke
