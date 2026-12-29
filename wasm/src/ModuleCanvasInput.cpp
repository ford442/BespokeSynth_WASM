/**
 * BespokeSynth WASM - Canvas pointer, wheel and keyboard input
 *
 * Hit tests walk the z-order top first (ModuleCanvas::mZOrder), so on overlap the module drawn
 * on top gets the click. Clicking a module raises it and selects it; Shift-click on a title bar
 * toggles it in the selection; Shift-drag on empty canvas draws a selection marquee; dragging a
 * selected title bar moves the whole selection (one undo step).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleHelp.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/modules/NoteClipModule.h"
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
         constexpr int kModCtrl = 4;
         constexpr int kModMeta = 8;

         constexpr int kKeyBackspace = 8;
         constexpr int kKeyEnter = 13;
         constexpr int kKeyEscape = 27;
         constexpr int kKeySpace = 32;
         constexpr int kKeyDelete = 46;
         constexpr int kKeyZero = 48;
         constexpr int kKeyOne = 49;
         constexpr int kKeyA = 65;
         constexpr int kKeyD = 68;
         constexpr int kKeyF = 70;
         constexpr int kKeyK = 75;
         constexpr int kKeyY = 89;
         constexpr int kKeyZ = 90;
         constexpr int kKeyF2 = 113;
         constexpr int kKeySlash = 191;
      }

      int ModuleCanvas::moduleAtWorldLocked(float worldX, float worldY) const
      {
         for (auto it = mZOrder.rbegin(); it != mZOrder.rend(); ++it)
         {
            const auto found = mModules.find(*it);
            if (found != mModules.end() && found->second->hitTest(worldX, worldY))
               return *it;
         }
         return -1;
      }

      bool ModuleCanvas::gestureActiveLocked() const
      {
         return mModDepthModuleId >= 0 || mControlModuleId >= 0 || mDraggedModuleId >= 0 || mIsMarquee || mIsPanning || mIsConnecting;
      }

      int ModuleCanvas::moduleAtScreen(float screenX, float screenY) const
      {
         ReadLock lock(mMutex);
         if (screenY < kTitleBarHeight || mRoll->contains(screenX, screenY))
            return -1;
         return moduleAtWorldLocked(canvasToWorldX(screenX), canvasToWorldY(screenY));
      }

      bool ModuleCanvas::dropTarget(float screenX, float screenY, int& moduleId, float& worldX, float& worldY) const
      {
         ReadLock lock(mMutex);
         moduleId = -1;
         if (screenY < kTitleBarHeight)
            return false;
         worldX = canvasToWorldX(screenX);
         worldY = canvasToWorldY(screenY);
         moduleId = mRoll->contains(screenX, screenY) ? -1 : moduleAtWorldLocked(worldX, worldY);
         return true;
      }

      void ModuleCanvas::onMouseDown(float x, float y, int button, int modifiers)
      {
         Lock lock(mMutex);
         if (mLocked)
            return;
         mLastMouseX = x;
         mLastMouseY = y;
         mHoverModuleId = -1; // a click dismisses the tooltip until the pointer moves
         const bool shift = (modifiers & kModShift) != 0;

         // A click anywhere ends in-place text editing (and keeps what was typed).
         if (mTextEditKind != TextEditKind::None)
            commitTextEditLocked();

         if (mContextMenuModuleId >= 0)
         {
            if (handleContextMenuClickLocked(x, y))
               return;
            closeContextMenu();
            if (button != 0)
               return;
         }

         if (!mSpawnMenuOpen && rollPressLocked(x, y, button, modifiers))
         {
            cancelMidiLearn();
            return;
         }

         // Shift-click a control arms MIDI learn; any other click disarms it. A Shift-click on a
         // title bar or empty canvas is a selection gesture instead.
         if (button == 0 && shift && y >= kTitleBarHeight && !mSpawnMenuOpen)
         {
            if (armMidiLearnAt(x, y))
               return;
         }
         if (mMidiLearnModuleId >= 0)
            cancelMidiLearn();

         // The title-bar buttons are discoverable alternatives to right-click and keys.
         if (y < kTitleBarHeight)
         {
            const float btnW = 112.0f;
            const float btnH = 24.0f;
            const float btnTop = 8.0f;
            const bool inRow = y >= btnTop && y <= btnTop + btnH;
            if (button == 0 && inRow && x >= spawnButtonX() && x <= spawnButtonX() + btnW)
            {
               if (mSpawnMenuOpen)
                  closeSpawnMenu();
               else
                  openSpawnMenu(x, kTitleBarHeight + 4.0f);
               return;
            }
            if (button == 0 && inRow && x >= analyzerButtonX() && x <= analyzerButtonX() + kAnalyzerButtonWidth)
            {
               mShowAnalyzer = !mShowAnalyzer;
               closeSpawnMenu();
               return;
            }
            if (button == 0 && inRow && x >= fitButtonX() && x <= fitButtonX() + kFitButtonWidth)
            {
               closeSpawnMenu();
               zoomToFit();
               return;
            }
            if (mSpawnMenuOpen)
               closeSpawnMenu();
            return;
         }

         if (mSpawnMenuOpen)
         {
            handleSpawnMenuClickLocked(x, y);
            return;
         }

         const float worldX = canvasToWorldX(x);
         const float worldY = canvasToWorldY(y);
         const int hitModule = moduleAtWorldLocked(worldX, worldY);

         if (button == 2)
         {
            if (removeConnectionAt(x, y))
            {
               publishAudioGraphSnapshotLocked();
               return;
            }
            if (hitModule >= 0)
            {
               openContextMenu(hitModule, x, y);
               return;
            }
            openSpawnMenu(x, y);
            return;
         }
         if (button == 1)
         {
            // Middle-drag pans from anywhere.
            mIsPanning = true;
            mPanStartX = x;
            mPanStartY = y;
            return;
         }

         if (button == 0)
         {
            int sourceId = -1;
            int sourcePort = -1;
            if (findPortAt(worldX, worldY, true, sourceId, sourcePort))
            {
               mIsConnecting = true;
               mRedragActive = false;
               mConnectSourceId = sourceId;
               mConnectSourcePort = sourcePort;
               mConnectEndX = x;
               mConnectEndY = y;
               mConnectTargetCompatible = true;
               return;
            }
            if (beginCableRedragLocked(worldX, worldY))
            {
               mConnectEndX = x;
               mConnectEndY = y;
               return;
            }
         }

         // Alt-drag on a modulated control sets the depth of its newest cable.
         if (button == 0 && (modifiers & kModAlt) != 0 && hitModule >= 0 &&
             beginModDepthGestureLocked(hitModule, worldX, worldY))
            return;

         if (hitModule >= 0)
         {
            Module* module = mModules[hitModule].get();
            bringToFront(hitModule);

            // Transport play/stop button.
            if (button == 0 && module == mTransport && !module->isMinimized() && mTransport->playButtonAt(worldX, worldY))
            {
               toggleTransportPlaying();
               return;
            }

            const bool onTitleBar = module->hitTitleBar(worldX, worldY);
            if (button == 0 && shift && onTitleBar)
            {
               // Shift-click toggles membership; no drag starts.
               const auto it = std::find(mSelection.begin(), mSelection.end(), hitModule);
               if (it != mSelection.end())
                  mSelection.erase(it);
               else
                  mSelection.push_back(hitModule);
               return;
            }

            if (button == 0 && !onTitleBar && !shift && clipModuleLocked(hitModule) && clipModuleLocked(hitModule)->editButtonAt(worldX, worldY))
            {
               if (!isSelected(hitModule))
                  selectOnlyLocked(hitModule);
               openNoteEditor(hitModule);
               return;
            }

            // A slot or the Store button of a snapshots module.
            if (button == 0 && !onTitleBar && !module->isMinimized() && handleScenePressLocked(hitModule, worldX, worldY))
            {
               if (!isSelected(hitModule))
                  selectOnlyLocked(hitModule);
               return;
            }

            // In-module controls take priority over dragging.
            if (button == 0 && !onTitleBar && !module->isMinimized())
            {
               // Snapshot before handleMouseDown: clicks (step toggles) change values immediately.
               auto before = savedControlMap(*module);
               if (module->handleMouseDown(worldX, worldY))
               {
                  mControlModuleId = hitModule;
                  mGestureControls = std::move(before);
                  syncModuleParamsLocked(hitModule);
                  return;
               }
            }

            if (!isSelected(hitModule))
               selectOnlyLocked(hitModule);

            if (onTitleBar)
            {
               // Drag the whole selection; the release records one undo step.
               mDraggedModuleId = hitModule;
               mGroupDragStart.clear();
               for (const int id : mSelection)
               {
                  if (const Module* selected = std::as_const(*this).getModule(id))
                     mGroupDragStart[id] = { selected->getX(), selected->getY() };
               }
               return;
            }
            if (button == 0)
               return; // a body click selects
         }

         // Empty canvas: Shift-drag draws a selection marquee; any other drag pans.
         if (button == 0 && shift)
         {
            mIsMarquee = true;
            mMarqueeStartX = mMarqueeEndX = x;
            mMarqueeStartY = mMarqueeEndY = y;
            mMarqueeBaseSelection = mSelection;
            return;
         }
         if (button == 0)
            mSelection.clear();

         mIsPanning = true;
         mPanStartX = x;
         mPanStartY = y;
      }

      void ModuleCanvas::onMouseUp(float x, float y, int button)
      {
         Lock lock(mMutex);
         if (mRoll->gestureActive() && syncRollLocked())
         {
            mRoll->pointerUp(x, y);
            return;
         }
         if (mIsConnecting && button == 0)
         {
            const float worldX = canvasToWorldX(x);
            const float worldY = canvasToWorldY(y);
            int destId = -1;
            int destPort = -1;
            std::string control;
            const bool landed = findDropTargetLocked(worldX, worldY, destId, destPort, control) &&
                                portsAreCompatible(mConnectSourceId, mConnectSourcePort, destId, destPort);
            if (mRedragActive)
            {
               // The lifted cable is already gone (unrecorded). Dropping it on a port rewires it;
               // anywhere else deletes it. Either way it is one undo step.
               const UndoConnection& original = mRedragOriginal;
               const bool same = landed && destId == original.destModuleId && destPort == original.destPortIndex;
               if (same)
               {
                  connectLocked(original);
               }
               else
               {
                  UndoCommand group;
                  group.kind = UndoCommand::Kind::Group;
                  group.children.push_back(UndoCommand::cable(UndoCommand::Kind::Disconnect, original));
                  // Moved to another input or control: a new cable there, keeping depth and polarity.
                  UndoConnection moved = original;
                  moved.destModuleId = destId;
                  moved.destPortIndex = destPort;
                  if (landed && connectLocked(moved))
                     group.children.push_back(UndoCommand::cable(UndoCommand::Kind::Connect, moved));
                  if (group.children.size() == 1)
                     recordLocked(std::move(group.children.front()));
                  else
                     recordLocked(std::move(group));
               }
            }
            else if (landed)
            {
               connectModules(mConnectSourceId, mConnectSourcePort, destId, destPort);
            }
         }
         else if (mRedragActive)
         {
            // Released by another button or cancelled: put the cable back.
            connectLocked(mRedragOriginal);
         }
         if (mControlModuleId >= 0)
         {
            Module* mod = getModule(mControlModuleId);
            if (mod)
               mod->handleMouseUp();
            syncModuleParamsLocked(mControlModuleId);
         }
         commitGestureLocked();
         endModDepthGestureLocked();
         mControlModuleId = -1;
         mDraggedModuleId = -1;
         mIsPanning = false;
         mIsMarquee = false;
         mIsConnecting = false;
         mRedragActive = false;
         mConnectSourceId = -1;
         mConnectSourcePort = -1;
         mConnectTargetModuleId = -1;
         mConnectTargetControl.clear();
      }

      void ModuleCanvas::cancelPointerInteraction()
      {
         Lock lock(mMutex);
         mRoll->cancelGesture();
         if (mControlModuleId >= 0)
         {
            if (Module* mod = getModule(mControlModuleId))
               mod->handleMouseUp();
            syncModuleParamsLocked(mControlModuleId);
         }
         if (mRedragActive)
         {
            connectLocked(mRedragOriginal);
            mRedragActive = false;
         }
         // Value/position changes already happened; keep them undoable.
         commitGestureLocked();
         endModDepthGestureLocked();
         mConnectTargetModuleId = -1;
         mConnectTargetControl.clear();
         mControlModuleId = -1;
         mDraggedModuleId = -1;
         mIsPanning = false;
         mIsMarquee = false;
         mIsConnecting = false;
         mConnectSourceId = -1;
         mConnectSourcePort = -1;
      }

      void ModuleCanvas::onLongPress(float x, float y)
      {
         Lock lock(mMutex);
         if (mLocked || mSpawnMenuOpen || mContextMenuModuleId >= 0)
            return;
         if (syncRollLocked() && mRoll->contains(x, y))
         {
            mRoll->longPress(x, y);
            return;
         }
         if (y < kTitleBarHeight)
            return;
         const int hitModule = moduleAtWorldLocked(canvasToWorldX(x), canvasToWorldY(y));
         cancelPointerInteraction();
         // Touch has no right button: a long press is the context menu on a module (delete,
         // duplicate, ...) and the spawn menu on empty canvas.
         if (hitModule >= 0)
            openContextMenu(hitModule, x, y);
         else
            openSpawnMenu(x, y);
      }

      void ModuleCanvas::onMouseMove(float x, float y, float prevX, float prevY)
      {
         Lock lock(mMutex);
         mLastMouseX = x;
         mLastMouseY = y;
         if (!mSpawnMenuOpen && syncRollLocked() && (mRoll->gestureActive() || mRoll->contains(x, y)) && !gestureActiveLocked())
         {
            mRoll->pointerMove(x, y);
            updateHoverLocked(x, y);
            return;
         }
         if (mModDepthModuleId >= 0)
         {
            updateModDepthGestureLocked(canvasToWorldX(x));
         }
         else if (mControlModuleId >= 0)
         {
            Module* mod = getModule(mControlModuleId);
            if (mod)
            {
               const float dx = (x - prevX) / mScale;
               const float dy = (y - prevY) / mScale;
               mod->handleMouseDrag(canvasToWorldX(x), canvasToWorldY(y), dx, dy);
               syncModuleParamsLocked(mControlModuleId);
            }
         }
         else if (mDraggedModuleId >= 0)
         {
            const float dx = (x - prevX) / mScale;
            const float dy = (y - prevY) / mScale;
            for (const auto& [id, start] : mGroupDragStart)
            {
               if (Module* mod = getModule(id))
                  mod->setPosition(mod->getX() + dx, mod->getY() + dy);
            }
         }
         else if (mIsMarquee)
         {
            mMarqueeEndX = x;
            mMarqueeEndY = y;
            // Live selection: everything the rectangle touches, added to what was selected before.
            const float x0 = canvasToWorldX(std::min(mMarqueeStartX, x));
            const float x1 = canvasToWorldX(std::max(mMarqueeStartX, x));
            const float y0 = canvasToWorldY(std::min(mMarqueeStartY, y));
            const float y1 = canvasToWorldY(std::max(mMarqueeStartY, y));
            mSelection = mMarqueeBaseSelection;
            for (const int id : mZOrder)
            {
               const Module& module = *mModules[id];
               const bool touches = module.getX() <= x1 && module.getX() + module.getWidth() >= x0 &&
                                    module.getY() <= y1 && module.getY() + module.visualHeight() >= y0;
               if (touches && std::find(mSelection.begin(), mSelection.end(), id) == mSelection.end())
                  mSelection.push_back(id);
            }
         }
         else if (mIsPanning)
         {
            mOffsetX += (x - prevX) / mScale;
            mOffsetY += (y - prevY) / mScale;
            mViewMoveFrames = kViewSettleFrames;
         }

         if (mIsConnecting)
         {
            mConnectEndX = x;
            mConnectEndY = y;
            int destId = -1;
            int destPort = -1;
            const bool overTarget =
            findDropTargetLocked(canvasToWorldX(x), canvasToWorldY(y), destId, destPort, mConnectTargetControl);
            mConnectTargetModuleId = overTarget && !mConnectTargetControl.empty() ? destId : -1;
            mConnectTargetCompatible =
            !overTarget || portsAreCompatible(mConnectSourceId, mConnectSourcePort, destId, destPort);
         }

         if (mSpawnMenuOpen)
            handleSpawnMenuHoverLocked(x, y);
         if (mContextMenuModuleId >= 0)
         {
            const float rowY = y - mContextMenuRenderY - kContextMenuPad;
            const int row = rowY >= 0.0f ? static_cast<int>(rowY / kContextMenuRowHeight) : -1;
            if (x >= mContextMenuRenderX && x <= mContextMenuRenderX + kContextMenuWidth && row >= 0 &&
                row < static_cast<int>(contextMenuItems().size()))
               mContextMenuSelected = row;
         }
         updateHoverLocked(x, y);
      }

      void ModuleCanvas::updateHoverLocked(float x, float y)
      {
         const int previousModule = mHoverModuleId;
         const std::string previousControl = mHoverControl;
         const bool previousTitleBar = mHoverTitleBar;
         updateHoverTargetLocked(x, y);
         if (mHoverModuleId != previousModule || mHoverControl != previousControl ||
             mHoverTitleBar != previousTitleBar)
            mHoverFrames = 0;
      }

      void ModuleCanvas::updateHoverTargetLocked(float x, float y)
      {
         mHoverModuleId = -1;
         mHoverControl.clear();
         mHoverTitleBar = false;
         mHoverCable = -1;
         // No tooltip while a gesture, a menu or a text field owns the pointer.
         if (mSpawnMenuOpen || mContextMenuModuleId >= 0 || mTextEditKind != TextEditKind::None || mControlModuleId >= 0 ||
             mDraggedModuleId >= 0 || mIsPanning || mIsMarquee || mIsConnecting || mModDepthModuleId >= 0 ||
             y < kTitleBarHeight || mRoll->contains(x, y))
            return;
         const float worldX = canvasToWorldX(x);
         const float worldY = canvasToWorldY(y);
         const int id = moduleAtWorldLocked(worldX, worldY);
         if (id < 0)
         {
            // A cable that shows its signal gets a scope under the pointer.
            if (liveCablesLocked())
               mHoverCable = connectionAtScreenLocked(x, y);
            return;
         }
         const Module& module = *mModules[id];
         mHoverModuleId = id;
         mHoverTitleBar = worldY < module.getY() + Module::kTitleBarHeight;
         if (!mHoverTitleBar)
            mHoverControl = module.controlNameAt(worldX, worldY);
      }

      std::string ModuleCanvas::hoverHelpText() const
      {
         ReadLock lock(mMutex);
         const auto it = mModules.find(mHoverModuleId);
         if (it == mModules.end())
            return {};
         const Module& module = *it->second;
         const ModuleHelp& help = ModuleHelp::instance();
         if (!mHoverControl.empty())
            return help.controlTooltip(module.serializedType(), mHoverControl);
         return mHoverTitleBar ? help.description(module.serializedType()) : std::string();
      }

      void ModuleCanvas::onMouseWheel(float deltaX, float deltaY, float mouseX, float mouseY)
      {
         Lock lock(mMutex);
         (void)deltaX;
         if (mLocked)
            return;
         // Over the spawn / find menu the wheel scrolls its rows.
         if (scrollSpawnMenuLocked(deltaY, mouseX, mouseY))
            return;
         const float zoomFactor = std::max(0.1f, 1.0f - deltaY * 0.001f);
         zoom(zoomFactor, mouseX, mouseY);
      }

      void ModuleCanvas::onKeyDown(int keyCode, int modifiers)
      {
         Lock lock(mMutex);
         const bool command = (modifiers & (kModCtrl | kModMeta)) != 0;
         const bool shift = (modifiers & kModShift) != 0;
         if (mLocked)
         {
            if (keyCode == kKeySpace && (modifiers & kModAlt) == 0)
               toggleTransportPlaying();
            return;
         }

         if (mTextEditKind != TextEditKind::None)
         {
            handleTextEditKeyLocked(keyCode, modifiers);
            return;
         }

         if (mContextMenuModuleId >= 0)
         {
            handleContextMenuKeyLocked(keyCode);
            return;
         }

         if (mMidiLearnModuleId >= 0)
         {
            if (keyCode == kKeyEscape)
            {
               cancelMidiLearn();
               return;
            }
            if (keyCode == kKeyDelete || keyCode == kKeyBackspace)
            {
               // Forget the armed control's CC binding.
               removeMidiCcBinding(mMidiLearnModuleId, mMidiLearnControl);
               cancelMidiLearn();
               return;
            }
         }

         if (!mSpawnMenuOpen && syncRollLocked() && mRoll->key(keyCode, modifiers))
            return;

         // Ctrl/Cmd+Z undo, Ctrl/Cmd+Shift+Z or Ctrl+Y redo.
         if (!mSpawnMenuOpen && command && (keyCode == kKeyZ || keyCode == kKeyY))
         {
            if (keyCode == kKeyY || shift)
               redo();
            else
               undo();
            return;
         }

         if (!mSpawnMenuOpen && ((keyCode == kKeySlash || keyCode == '/') || (command && keyCode == kKeyK)))
         {
            openSpawnMenu(mLastMouseX, std::max(mLastMouseY, kTitleBarHeight + 4.0f));
            return;
         }
         if (!mSpawnMenuOpen && command && keyCode == kKeyF)
         {
            openFindMenu();
            return;
         }

         if (mSpawnMenuOpen)
         {
            handleSpawnMenuKeyLocked(keyCode, modifiers);
            return;
         }

         if (command && keyCode == kKeyA)
         {
            selectAll();
            return;
         }
         if (command && keyCode == kKeyD)
         {
            duplicateSelection();
            return;
         }
         // Shift+1 frames everything (or the selection), Shift+0 is 100%. The web host sends the
         // shifted character ('!' / ')' on a US layout), native hosts the digit.
         if (shift && !command && (keyCode == kKeyOne || keyCode == '!'))
         {
            zoomToFit();
            return;
         }
         if (shift && !command && (keyCode == kKeyZero || keyCode == ')'))
         {
            resetZoom();
            return;
         }
         if (keyCode == kKeyF2 && mSelection.size() == 1)
         {
            beginRename(mSelection.front());
            return;
         }
         if (keyCode == kKeyEscape)
         {
            mSelection.clear();
            return;
         }

         if (keyCode == kKeySpace && mTransport && (modifiers & kModAlt) == 0)
         {
            toggleTransportPlaying();
            return;
         }

         if (keyCode == kKeyDelete || keyCode == kKeyBackspace)
         {
            deleteSelection();
            return;
         }
         if (keyCode == kKeyEnter && mSelection.size() == 1)
            openNoteEditor(mSelection.front()); // of a note clip; nothing else has notes to edit
      }

   } // namespace wasm
} // namespace bespoke
