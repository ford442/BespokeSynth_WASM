/**
 * BespokeSynth WASM - Canvas editing: selection, z-order, clipboard, module attributes, view
 * commands, the module context menu, in-place text editing and cable re-drag.
 *
 * Every edit here goes through the undo stack (UndoStack.h): a multi-module delete, paste or
 * duplicate is one Group command.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/ModuleHelp.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmPatchState.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr size_t kMaxCommentLength = 2000;
         constexpr float kPasteStep = 30.0f; // duplicate offset, world units
         constexpr float kFitMargin = 40.0f; // px around fitted modules
         constexpr float kFitMaxScale = 1.5f;

         constexpr int kKeyBackspace = 8;
         constexpr int kKeyEnter = 13;
         constexpr int kKeyEscape = 27;
         constexpr int kKeyUp = 38;
         constexpr int kKeyDown = 40;

         /** Drops the last UTF-8 character. */
         void popUtf8(std::string& text)
         {
            while (!text.empty())
            {
               const unsigned char c = static_cast<unsigned char>(text.back());
               text.pop_back();
               if ((c & 0xC0) != 0x80)
                  break;
            }
         }

         /** Keeps printable text: no control characters except newlines where allowed. */
         std::string printableText(const std::string& text, bool allowNewlines)
         {
            std::string out;
            for (const char c : text)
            {
               const unsigned char u = static_cast<unsigned char>(c);
               if (u >= 0x20 && u != 0x7F)
                  out.push_back(c);
               else if (allowNewlines && c == '\n')
                  out.push_back(c);
            }
            return out;
         }
      }

      // ---------------------------------------------------------------------------------------
      // Selection and z-order
      // ---------------------------------------------------------------------------------------

      bool ModuleCanvas::isPermanentLocked(int moduleId) const
      {
         return (mTransport && moduleId == mTransport->getId()) || (mScaleModule && moduleId == mScaleModule->getId());
      }

      std::vector<int> ModuleCanvas::selection() const
      {
         ReadLock lock(mMutex);
         return mSelection;
      }

      bool ModuleCanvas::isSelected(int moduleId) const
      {
         ReadLock lock(mMutex);
         return std::find(mSelection.begin(), mSelection.end(), moduleId) != mSelection.end();
      }

      void ModuleCanvas::setSelection(const std::vector<int>& moduleIds)
      {
         Lock lock(mMutex);
         mSelection.clear();
         for (const int id : moduleIds)
         {
            if (mModules.count(id) && std::find(mSelection.begin(), mSelection.end(), id) == mSelection.end())
               mSelection.push_back(id);
         }
      }

      void ModuleCanvas::selectOnlyLocked(int moduleId)
      {
         mSelection.clear();
         if (mModules.count(moduleId))
            mSelection.push_back(moduleId);
      }

      void ModuleCanvas::selectAll()
      {
         Lock lock(mMutex);
         mSelection = mZOrder;
      }

      void ModuleCanvas::clearSelection()
      {
         Lock lock(mMutex);
         mSelection.clear();
      }

      std::vector<int> ModuleCanvas::zOrder() const
      {
         ReadLock lock(mMutex);
         return mZOrder;
      }

      void ModuleCanvas::bringToFront(int moduleId)
      {
         Lock lock(mMutex);
         const auto it = std::find(mZOrder.begin(), mZOrder.end(), moduleId);
         if (it == mZOrder.end() || it + 1 == mZOrder.end())
            return;
         mZOrder.erase(it);
         mZOrder.push_back(moduleId);
      }

      UndoCommand ModuleCanvas::removeModuleCommandLocked(int moduleId) const
      {
         UndoCommand command;
         command.kind = UndoCommand::Kind::RemoveModule;
         const auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return command;
         command.module = captureModuleLocked(*it->second);
         for (const auto& conn : mConnections)
         {
            if (conn.sourceModuleId == moduleId || conn.destModuleId == moduleId)
               command.connections.push_back(cableOf(conn));
         }
         for (const auto& cable : mDanglingConnections)
         {
            if (cable.sourceModuleId == moduleId || cable.destModuleId == moduleId)
               command.connections.push_back(cable);
         }
         for (const auto& binding : mMidiCcMap)
         {
            if (binding.moduleId == moduleId)
               command.bindings.push_back(binding);
         }
         return command;
      }

      void ModuleCanvas::deleteModulesLocked(const std::vector<int>& moduleIds)
      {
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         for (const int id : moduleIds)
         {
            if (isPermanentLocked(id) || !mModules.count(id))
               continue;
            // Captured just before each delete, so a cable between two deleted modules is in the
            // first one's command only and undo (reverse order) restores it once both exist.
            group.children.push_back(removeModuleCommandLocked(id));
            deleteModuleLocked(id);
         }
         if (group.children.size() == 1)
            recordLocked(std::move(group.children.front()));
         else if (!group.children.empty())
            recordLocked(std::move(group));
      }

      void ModuleCanvas::deleteSelection()
      {
         Lock lock(mMutex);
         const std::vector<int> ids = mSelection;
         deleteModulesLocked(ids);
         mSelection.clear();
      }

      // ---------------------------------------------------------------------------------------
      // Clipboard
      // ---------------------------------------------------------------------------------------

      std::string ModuleCanvas::copyModulesJsonLocked(const std::vector<int>& moduleIds) const
      {
         StateSnapshot snapshot;
         snapshot.schemaVersion = kPatchSchemaVersion;
         snapshot.transportBPM = mTransport ? mTransport->getBPM() : 120.0f;
         auto included = [&moduleIds](int id)
         {
            return std::find(moduleIds.begin(), moduleIds.end(), id) != moduleIds.end();
         };
         // Drawing order, so pasted modules stack the same way.
         for (const int id : mZOrder)
         {
            if (!included(id) || isPermanentLocked(id))
               continue;
            const Module& module = *mModules.at(id);
            StateModule state;
            state.id = id;
            state.type = module.serializedType();
            state.x = module.getX();
            state.y = module.getY();
            state.minimized = module.isMinimized();
            state.enabled = module.isEnabled();
            state.title = module.getTitle();
            state.controls = savedControlMap(module);
            state.extras = moduleStringMap(module);
            snapshot.modules.push_back(std::move(state));
         }
         if (snapshot.modules.empty())
            return {};
         for (const auto& conn : mConnections)
         {
            if (included(conn.sourceModuleId) && included(conn.destModuleId))
               snapshot.connections.push_back(cableOf(conn));
         }
         for (const auto& cable : mDanglingConnections)
         {
            if (included(cable.sourceModuleId) && included(cable.destModuleId))
               snapshot.connections.push_back(cable);
         }
         return serializePatchState(snapshot, 0);
      }

      std::string ModuleCanvas::copySelectionJson() const
      {
         ReadLock lock(mMutex);
         return copyModulesJsonLocked(mSelection);
      }

      std::vector<int> ModuleCanvas::pasteSnapshotLocked(const StateSnapshot& snapshot, float worldCenterX, float worldCenterY,
                                                         bool sameCanvas, UndoCommand group)
      {
         std::vector<int> created;
         float minX = std::numeric_limits<float>::max(), minY = std::numeric_limits<float>::max();
         float maxX = std::numeric_limits<float>::lowest(), maxY = std::numeric_limits<float>::lowest();
         for (const auto& state : snapshot.modules)
         {
            if (state.type == "transport" || state.type == "scale" || !std::isfinite(state.x) || !std::isfinite(state.y))
               continue;
            minX = std::min(minX, state.x);
            minY = std::min(minY, state.y);
            maxX = std::max(maxX, state.x);
            maxY = std::max(maxY, state.y);
         }
         if (minX > maxX)
            return created;
         const float dx = worldCenterX - (minX + maxX) * 0.5f;
         const float dy = worldCenterY - (minY + maxY) * 0.5f;

         std::unordered_map<int, int> idMap;
         {
            UndoSuppressor suppress(mUndoSuppressDepth);
            for (const auto& state : snapshot.modules)
            {
               if (state.type == "transport" || state.type == "scale" || !std::isfinite(state.x) || !std::isfinite(state.y))
                  continue;
               const int id = createModuleOrPlaceholderLocked(state.type, state.x + dx, state.y + dy, mNextModuleId);
               Module* module = getModule(id);
               if (!module)
                  continue;
               applyStateModuleLocked(*module, state);
               module->setPosition(state.x + dx, state.y + dy);
               idMap[state.id] = id;
               created.push_back(id);
               UndoCommand add;
               add.kind = UndoCommand::Kind::AddModule;
               add.module = captureModuleLocked(*module);
               group.children.push_back(std::move(add));
            }
            // The slots of a pasted snapshots module follow the modules pasted with it.
            for (UndoCommand& add : group.children)
            {
               if (add.kind != UndoCommand::Kind::AddModule)
                  continue;
               SnapshotsModule* snapshots = snapshotsLocked(add.module.id);
               if (!snapshots)
                  continue;
               snapshots->remapModules(idMap, sameCanvas);
               add.module = captureModuleLocked(*snapshots);
            }
            for (const auto& cable : snapshot.connections)
            {
               const auto source = idMap.find(cable.sourceModuleId);
               const auto dest = idMap.find(cable.destModuleId);
               if (source == idMap.end() || dest == idMap.end())
                  continue;
               UndoConnection connection = cable;
               connection.sourceModuleId = source->second;
               connection.destModuleId = dest->second;
               if (isPlaceholderLocked(connection.sourceModuleId) || isPlaceholderLocked(connection.destModuleId))
               {
                  // Kept as a dangling cable; deleting the placeholder (undo) drops it with it.
                  restoreCableLocked(connection);
                  continue;
               }
               if (connectLocked(connection))
                  group.children.push_back(UndoCommand::cable(UndoCommand::Kind::Connect, connection));
            }
         }
         if (!group.children.empty())
            recordLocked(std::move(group));
         mSelection = created;
         publishAudioGraphSnapshotLocked();
         return created;
      }

      std::vector<int> ModuleCanvas::pasteJson(const std::string& json, float screenX, float screenY)
      {
         Lock lock(mMutex);
         StateSnapshot snapshot;
         int viewMode = 0;
         std::string error;
         if (json.empty() || !deserializePatchState(json, snapshot, viewMode, error))
            return {};
         pastePointLocked(screenX, screenY);
         return pasteSnapshotLocked(snapshot, canvasToWorldX(screenX), canvasToWorldY(screenY), false);
      }

      void ModuleCanvas::pastePointLocked(float& screenX, float& screenY) const
      {
         const float viewW = mViewWidth > 0 ? static_cast<float>(mViewWidth) : 1280.0f;
         const float viewH = mViewHeight > 0 ? static_cast<float>(mViewHeight) : 720.0f;
         if (screenX >= 0.0f && screenX <= viewW && screenY >= kTitleBarHeight && screenY <= viewH)
            return;
         screenX = viewW * 0.5f;
         screenY = kTitleBarHeight + (viewH - kTitleBarHeight) * 0.5f;
      }

      std::vector<int> ModuleCanvas::duplicateSelection()
      {
         Lock lock(mMutex);
         const std::string json = copyModulesJsonLocked(mSelection);
         StateSnapshot snapshot;
         int viewMode = 0;
         std::string error;
         if (json.empty() || !deserializePatchState(json, snapshot, viewMode, error))
            return {};
         float minX = std::numeric_limits<float>::max(), minY = std::numeric_limits<float>::max();
         float maxX = std::numeric_limits<float>::lowest(), maxY = std::numeric_limits<float>::lowest();
         for (const auto& state : snapshot.modules)
         {
            minX = std::min(minX, state.x);
            minY = std::min(minY, state.y);
            maxX = std::max(maxX, state.x);
            maxY = std::max(maxY, state.y);
         }
         return pasteSnapshotLocked(snapshot, (minX + maxX) * 0.5f + kPasteStep, (minY + maxY) * 0.5f + kPasteStep, true);
      }

      // ---------------------------------------------------------------------------------------
      // Module attributes
      // ---------------------------------------------------------------------------------------

      bool ModuleCanvas::setModuleEnabled(int moduleId, bool enabled)
      {
         Lock lock(mMutex);
         Module* module = getModule(moduleId);
         if (!module || isPermanentLocked(moduleId) || module->isEnabled() == enabled)
            return false;
         recordLocked(UndoCommand::setAttribute(moduleId, "enabled", module->isEnabled() ? 1.0f : 0.0f, enabled ? 1.0f : 0.0f));
         module->setEnabled(enabled);
         publishAudioGraphSnapshotLocked();
         return true;
      }

      bool ModuleCanvas::setModuleMinimized(int moduleId, bool minimized)
      {
         Lock lock(mMutex);
         Module* module = getModule(moduleId);
         if (!module || module->isMinimized() == minimized)
            return false;
         recordLocked(UndoCommand::setAttribute(moduleId, "minimized", module->isMinimized() ? 1.0f : 0.0f, minimized ? 1.0f : 0.0f));
         module->setMinimized(minimized);
         return true;
      }

      bool ModuleCanvas::setModuleTitle(int moduleId, const std::string& title)
      {
         Lock lock(mMutex);
         Module* module = getModule(moduleId);
         if (!module)
            return false;
         std::string clean = printableText(title, false);
         truncateUtf8(clean, kMaxModuleTitleLength);
         // Typing the default name back clears the custom title.
         if (clean == module->getName())
            clean.clear();
         if (clean == module->getTitle())
            return false;
         recordLocked(UndoCommand::setTitle(moduleId, module->getTitle(), clean));
         module->setTitle(clean);
         return true;
      }

      // ---------------------------------------------------------------------------------------
      // Stem recording
      // ---------------------------------------------------------------------------------------

      bool ModuleCanvas::setModuleStemArmed(int moduleId, bool armed)
      {
         Lock lock(mMutex);
         Module* module = getModule(moduleId);
         if (!module || module->isStemArmed() == armed)
            return false;
         if (armed)
         {
            if (!module->hasAudioOutput() || module->getType() == "output")
               return false;
            if (static_cast<int>(stemArmedModules().size()) >= kMaxStemArmed)
            {
               if (mNoticeListener)
                  mNoticeListener("At most " + std::to_string(kMaxStemArmed) + " stems can be armed");
               return false;
            }
         }
         module->setStemArmed(armed);
         return true;
      }

      std::vector<int> ModuleCanvas::stemArmedModules() const
      {
         ReadLock lock(mMutex);
         std::vector<int> ids;
         for (const auto& [id, module] : mModules)
         {
            if (module->isStemArmed())
               ids.push_back(id);
         }
         std::sort(ids.begin(), ids.end());
         return ids;
      }

      void ModuleCanvas::setRecordingActive(bool active)
      {
         Lock lock(mMutex);
         mRecordingActive = active;
      }

      bool ModuleCanvas::isRecordingActive() const
      {
         ReadLock lock(mMutex);
         return mRecordingActive;
      }

      // ---------------------------------------------------------------------------------------
      // View
      // ---------------------------------------------------------------------------------------

      void ModuleCanvas::fitWorldRectLocked(float minX, float minY, float maxX, float maxY)
      {
         const float viewW = mViewWidth > 0 ? static_cast<float>(mViewWidth) : 1280.0f;
         // Above the note editor, unless that covers the canvas.
         const bool docked = mRoll->isOpen() && !mRoll->layout().full;
         const float bottom = docked ? dockTopLocked() : (mViewHeight > 0 ? static_cast<float>(mViewHeight) : 720.0f);
         const float viewH = std::max(1.0f, bottom - kTitleBarHeight);
         const float w = std::max(1.0f, maxX - minX);
         const float h = std::max(1.0f, maxY - minY);
         const float scale = std::min((viewW - 2.0f * kFitMargin) / w, (viewH - 2.0f * kFitMargin) / h);
         mScale = std::max(kMinScale, std::min(kFitMaxScale, std::isfinite(scale) ? scale : 1.0f));
         mOffsetX = viewW * 0.5f / mScale - (minX + maxX) * 0.5f;
         mOffsetY = viewH * 0.5f / mScale - (minY + maxY) * 0.5f;
      }

      void ModuleCanvas::zoomToFit()
      {
         Lock lock(mMutex);
         float minX = std::numeric_limits<float>::max(), minY = std::numeric_limits<float>::max();
         float maxX = std::numeric_limits<float>::lowest(), maxY = std::numeric_limits<float>::lowest();
         const std::vector<int>& ids = mSelection.empty() ? mZOrder : mSelection;
         for (const int id : ids)
         {
            const auto it = mModules.find(id);
            if (it == mModules.end())
               continue;
            const Module& module = *it->second;
            minX = std::min(minX, module.getX());
            minY = std::min(minY, module.getY());
            maxX = std::max(maxX, module.getX() + module.getWidth());
            maxY = std::max(maxY, module.getY() + module.visualHeight());
         }
         if (minX <= maxX)
            fitWorldRectLocked(minX, minY, maxX, maxY);
      }

      void ModuleCanvas::fitOpenedPatch(int viewWidth, int viewHeight)
      {
         Lock lock(mMutex);
         // A patch can be opened before the first frame: the surface, not the last frame, has the size.
         if (viewWidth > 0 && viewHeight > 0)
         {
            mViewWidth = viewWidth;
            mViewHeight = viewHeight;
         }
         mSelection.clear();
         zoomToFit();
         if (mScale > 1.0f)
         {
            const float viewW = static_cast<float>(mViewWidth);
            const float viewH = static_cast<float>(mViewHeight) - kTitleBarHeight;
            const float centerX = viewW * 0.5f / mScale - mOffsetX;
            const float centerY = viewH * 0.5f / mScale - mOffsetY;
            mScale = 1.0f;
            mOffsetX = viewW * 0.5f - centerX;
            mOffsetY = viewH * 0.5f - centerY;
         }
      }

      void ModuleCanvas::resetZoom()
      {
         Lock lock(mMutex);
         const float viewW = mViewWidth > 0 ? static_cast<float>(mViewWidth) : 1280.0f;
         const float viewH = (mViewHeight > 0 ? static_cast<float>(mViewHeight) : 720.0f) - kTitleBarHeight;
         const float centerX = screenToWorldX(viewW * 0.5f);
         const float centerY = screenToWorldY(viewH * 0.5f);
         mScale = 1.0f;
         mOffsetX = viewW * 0.5f - centerX;
         mOffsetY = viewH * 0.5f - centerY;
      }

      bool ModuleCanvas::focusModule(int moduleId)
      {
         Lock lock(mMutex);
         const Module* module = std::as_const(*this).getModule(moduleId);
         if (!module)
            return false;
         const float viewW = mViewWidth > 0 ? static_cast<float>(mViewWidth) : 1280.0f;
         const float viewH = (mViewHeight > 0 ? static_cast<float>(mViewHeight) : 720.0f) - kTitleBarHeight;
         // Readable: at least 100% when zoomed far out.
         mScale = std::max(mScale, 1.0f);
         mOffsetX = viewW * 0.5f / mScale - (module->getX() + module->getWidth() * 0.5f);
         mOffsetY = viewH * 0.5f / mScale - (module->getY() + module->visualHeight() * 0.5f);
         selectOnlyLocked(moduleId);
         bringToFront(moduleId);
         return true;
      }

      // ---------------------------------------------------------------------------------------
      // Context menu
      // ---------------------------------------------------------------------------------------

      void ModuleCanvas::openContextMenu(int moduleId, float screenX, float screenY)
      {
         Lock lock(mMutex);
         if (!mModules.count(moduleId))
            return;
         closeSpawnMenu();
         cancelMidiLearn();
         if (!isSelected(moduleId))
            selectOnlyLocked(moduleId);
         mContextMenuModuleId = moduleId;
         mContextMenuX = screenX;
         mContextMenuY = screenY;
         mContextMenuRenderX = screenX;
         mContextMenuRenderY = screenY;
         mContextMenuSelected = 0;
         mHoverModuleId = -1;
         // A right-click on a control also offers its cables' settings and the performance page.
         mContextMenuControl.clear();
         mContextMenuSlot = -1;
         const Module& module = *mModules[moduleId];
         const float worldX = canvasToWorldX(screenX);
         const float worldY = canvasToWorldY(screenY);
         if (!module.isMinimized() && !module.hitTitleBar(worldX, worldY))
         {
            mContextMenuControl = module.controlNameAt(worldX, worldY);
            if (const SnapshotsModule* snapshots = snapshotsLocked(moduleId))
               mContextMenuSlot = snapshots->slotAt(worldX, worldY);
         }
      }

      bool ModuleCanvas::isContextMenuOpen() const
      {
         ReadLock lock(mMutex);
         return mContextMenuModuleId >= 0;
      }

      void ModuleCanvas::closeContextMenu()
      {
         Lock lock(mMutex);
         mContextMenuModuleId = -1;
      }

      std::vector<std::string> ModuleCanvas::contextMenuItems() const
      {
         ReadLock lock(mMutex);
         std::vector<std::string> items;
         const auto it = mModules.find(mContextMenuModuleId);
         if (it == mModules.end())
            return items;
         const Module& module = *it->second;
         const bool permanent = isPermanentLocked(module.getId());
         const size_t count = mSelection.size();
         if (!mContextMenuControl.empty())
         {
            const auto mods = modulationsOf(module.getId(), mContextMenuControl);
            const bool anyBipolar = std::any_of(mods.begin(), mods.end(), [](const ModulationInfo& m)
                                                {
                                                   return m.bipolar;
                                                });
            if (!mods.empty())
            {
               items.push_back(anyBipolar ? "Mod: make unipolar" : "Mod: make bipolar");
               items.push_back(std::string("Mod: curve ") + modCurveName(mods.back().curve));
               items.push_back("Mod: remove");
            }
            if (isPinned(module.getId(), mContextMenuControl))
               items.push_back("Unpin from performance");
            else if (isPinnableLocked(module.getId(), mContextMenuControl))
               items.push_back("Pin to performance");
         }
         appendSceneMenuItemsLocked(items);
         items.push_back("Rename");
         if (module.getType() == "comment")
            items.push_back("Edit text");
         if (!permanent)
            items.push_back(count > 1 ? "Duplicate " + std::to_string(count) : "Duplicate");
         if (!permanent && module.getType() != "comment")
            items.push_back(module.isEnabled() ? "Bypass" : "Enable");
         items.push_back(module.isMinimized() ? "Expand" : "Minimize");
         if (module.isStemArmed())
            items.push_back("Disarm stem");
         else if (module.hasAudioOutput() && module.getType() != "output")
            items.push_back("Arm stem");
         if (!ModuleHelp::instance().description(module.serializedType()).empty())
            items.push_back("Help");
         if (!permanent)
            items.push_back(count > 1 ? "Delete " + std::to_string(count) : "Delete");
         return items;
      }

      bool ModuleCanvas::runContextMenuItem(const std::string& label)
      {
         Lock lock(mMutex);
         const auto items = contextMenuItems();
         const auto it = std::find(items.begin(), items.end(), label);
         if (it == items.end())
            return false;
         runContextMenuItemLocked(static_cast<int>(it - items.begin()));
         return true;
      }

      void ModuleCanvas::runContextMenuItemLocked(int index)
      {
         const auto items = contextMenuItems();
         const int moduleId = mContextMenuModuleId;
         if (index < 0 || index >= static_cast<int>(items.size()) || !mModules.count(moduleId))
            return;
         const std::string item = items[static_cast<size_t>(index)];
         closeContextMenu();
         Module& module = *mModules[moduleId];
         if (item == "Mod: make unipolar" || item == "Mod: make bipolar")
            setControlModulationBipolarLocked(moduleId, mContextMenuControl, item == "Mod: make bipolar");
         else if (item.rfind("Mod: curve", 0) == 0)
            cycleControlModulationCurveLocked(moduleId, mContextMenuControl);
         else if (item == "Pin to performance" || item == "Unpin from performance")
            setPinned(moduleId, mContextMenuControl, item == "Pin to performance");
         else if (runSceneMenuItemLocked(moduleId, item))
            return;
         else if (item == "Mod: remove")
            removeControlModulationLocked(moduleId, mContextMenuControl);
         else if (item == "Rename")
            beginRename(moduleId);
         else if (item == "Edit text")
            beginCommentEdit(moduleId);
         else if (item.rfind("Duplicate", 0) == 0)
            duplicateSelection();
         else if (item == "Bypass" || item == "Enable")
            setModuleEnabled(moduleId, !module.isEnabled());
         else if (item == "Minimize" || item == "Expand")
            setModuleMinimized(moduleId, !module.isMinimized());
         else if (item == "Arm stem" || item == "Disarm stem")
            setModuleStemArmed(moduleId, item == "Arm stem");
         else if (item == "Help")
         {
            if (mNoticeListener)
               mNoticeListener(module.displayName() + ": " + ModuleHelp::instance().description(module.serializedType()));
         }
         else if (item.rfind("Delete", 0) == 0)
            deleteSelection();
      }

      bool ModuleCanvas::handleContextMenuClickLocked(float x, float y)
      {
         const int count = static_cast<int>(contextMenuItems().size());
         const float height = kContextMenuPad * 2.0f + static_cast<float>(count) * kContextMenuRowHeight;
         if (x < mContextMenuRenderX || x > mContextMenuRenderX + kContextMenuWidth || y < mContextMenuRenderY ||
             y > mContextMenuRenderY + height)
            return false;
         const float rowY = y - mContextMenuRenderY - kContextMenuPad;
         if (rowY >= 0.0f)
            runContextMenuItemLocked(static_cast<int>(rowY / kContextMenuRowHeight));
         return true;
      }

      void ModuleCanvas::handleContextMenuKeyLocked(int keyCode)
      {
         const int count = static_cast<int>(contextMenuItems().size());
         if (keyCode == kKeyEscape || count == 0)
            closeContextMenu();
         else if (keyCode == kKeyUp)
            mContextMenuSelected = (mContextMenuSelected + count - 1) % count;
         else if (keyCode == kKeyDown)
            mContextMenuSelected = (mContextMenuSelected + 1) % count;
         else if (keyCode == kKeyEnter)
            runContextMenuItemLocked(mContextMenuSelected);
      }

      void ModuleCanvas::renderContextMenu(Renderer2D& renderer, int viewWidth, int viewHeight)
      {
         const auto items = contextMenuItems();
         if (items.empty())
            return;
         const float height = kContextMenuPad * 2.0f + static_cast<float>(items.size()) * kContextMenuRowHeight;
         const float menuX = std::max(4.0f, std::min(mContextMenuX, static_cast<float>(viewWidth) - kContextMenuWidth - 4.0f));
         const float menuY = std::max(kTitleBarHeight + 4.0f, std::min(mContextMenuY, static_cast<float>(viewHeight) - height - 4.0f));
         mContextMenuRenderX = menuX;
         mContextMenuRenderY = menuY;

         renderer.fillColor(Color(0.12f, 0.12f, 0.14f, 0.98f));
         renderer.roundedRect(menuX, menuY, kContextMenuWidth, height, 5.0f);
         renderer.fill();
         renderer.strokeColor(Color(0.38f, 0.38f, 0.44f, 1.0f));
         renderer.strokeWidth(1.0f);
         renderer.roundedRect(menuX, menuY, kContextMenuWidth, height, 5.0f);
         renderer.stroke();
         for (size_t i = 0; i < items.size(); ++i)
         {
            const float rowY = menuY + kContextMenuPad + static_cast<float>(i) * kContextMenuRowHeight;
            if (static_cast<int>(i) == mContextMenuSelected)
            {
               renderer.fillColor(Color(0.24f, 0.30f, 0.34f, 1.0f));
               renderer.rect(menuX + 4.0f, rowY, kContextMenuWidth - 8.0f, kContextMenuRowHeight);
               renderer.fill();
            }
            const bool destructive = items[i].rfind("Delete", 0) == 0;
            drawText(renderer, menuX + 12.0f, textBaselineFromTop(rowY + 5.0f, 11.0f), items[i].c_str(),
                     destructive ? Color(1.0f, 0.55f, 0.5f, 1.0f) : UITheme::kTextPrimary, 11.0f);
         }
      }

      // ---------------------------------------------------------------------------------------
      // In-place text editing (rename, comment text)
      // ---------------------------------------------------------------------------------------

      void ModuleCanvas::beginRename(int moduleId)
      {
         Lock lock(mMutex);
         const Module* module = std::as_const(*this).getModule(moduleId);
         if (!module)
            return;
         closeSpawnMenu();
         mTextEditKind = TextEditKind::Title;
         mTextEditModuleId = moduleId;
         mTextEditBuffer = module->displayName();
      }

      void ModuleCanvas::beginCommentEdit(int moduleId)
      {
         Lock lock(mMutex);
         const Module* module = std::as_const(*this).getModule(moduleId);
         if (!module || module->getType() != "comment")
            return;
         closeSpawnMenu();
         mTextEditKind = TextEditKind::Comment;
         mTextEditModuleId = moduleId;
         mTextEditBuffer = module->getStringProperty("text");
      }

      bool ModuleCanvas::isEditingText() const
      {
         ReadLock lock(mMutex);
         return mTextEditKind != TextEditKind::None;
      }

      bool ModuleCanvas::isTextEntryActive() const
      {
         ReadLock lock(mMutex);
         return mSpawnMenuOpen || mTextEditKind != TextEditKind::None;
      }

      void ModuleCanvas::commitTextEditLocked()
      {
         const TextEditKind kind = mTextEditKind;
         const int moduleId = mTextEditModuleId;
         const int slot = mTextEditSlot;
         const std::string text = mTextEditBuffer;
         mTextEditKind = TextEditKind::None;
         mTextEditModuleId = -1;
         mTextEditBuffer.clear();
         if (kind == TextEditKind::Title)
            setModuleTitle(moduleId, text);
         else if (kind == TextEditKind::Comment)
            setModuleStringProperty(moduleId, "text", text);
         else if (kind == TextEditKind::SceneName)
            setSceneName(moduleId, slot, text);
      }

      void ModuleCanvas::handleTextEditKeyLocked(int keyCode, int modifiers)
      {
         const bool shift = (modifiers & 1) != 0;
         if (keyCode == kKeyEscape)
         {
            mTextEditKind = TextEditKind::None;
            mTextEditModuleId = -1;
            mTextEditBuffer.clear();
            return;
         }
         if (keyCode == kKeyEnter)
         {
            // Shift+Enter is a new line in a comment.
            if (mTextEditKind == TextEditKind::Comment && shift)
               onTextInput("\n");
            else
               commitTextEditLocked();
            return;
         }
         if (keyCode == kKeyBackspace)
         {
            popUtf8(mTextEditBuffer);
            return;
         }
         // Hosts that cannot send text (key codes only): printable ASCII, upper-case letters
         // reported as such, so Shift decides the case.
         if ((modifiers & (2 | 4 | 8)) == 0 && keyCode >= 32 && keyCode <= 126)
         {
            char c = static_cast<char>(keyCode);
            if (std::isalpha(static_cast<unsigned char>(c)))
               c = shift ? static_cast<char>(std::toupper(static_cast<unsigned char>(c)))
                         : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            onTextInput(std::string(1, c));
         }
      }

      void ModuleCanvas::onTextInput(const std::string& text)
      {
         Lock lock(mMutex);
         if (mTextEditKind != TextEditKind::None)
         {
            const bool comment = mTextEditKind == TextEditKind::Comment;
            mTextEditBuffer += printableText(text, comment);
            truncateUtf8(mTextEditBuffer, comment ? kMaxCommentLength : kMaxModuleTitleLength);
            return;
         }
         if (mSpawnMenuOpen)
         {
            // The search box keeps the characters it can match.
            for (const char c : text)
            {
               const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
               if (std::isalnum(static_cast<unsigned char>(lower)) || lower == ' ' || lower == '-' || lower == '_')
                  mSpawnMenuSearch.push_back(lower);
            }
            mSpawnMenuSelectedIndex = 0;
            mSpawnMenuScroll = 0;
         }
      }

      void ModuleCanvas::renderTextEdit(Renderer2D& renderer) const
      {
         if (mTextEditKind == TextEditKind::None)
            return;
         const Module* module = getModule(mTextEditModuleId);
         if (!module)
            return;
         const float x = worldToScreenX(module->getX());
         const float y = worldToScreenY(module->getY());
         const float w = std::max(120.0f, module->getWidth() * mScale);
         const float font = 11.0f;
         // A caret that blinks with the frame count would need a clock; a bar is enough.
         const std::string shown = mTextEditBuffer + "|";
         renderer.fontSize(font);
         const auto lines = mTextEditKind == TextEditKind::Comment ? wrapText(renderer, shown, w - 12.0f, 12)
                                                                   : std::vector<std::string>{ shown };
         const float lineStep = textLineSpacing(font, 1.0f);
         const float h = 8.0f + lineStep * static_cast<float>(std::max<size_t>(1, lines.size()));
         renderer.fillColor(Color(0.08f, 0.08f, 0.10f, 0.97f));
         renderer.roundedRect(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 3.0f);
         renderer.fill();
         renderer.strokeColor(UITheme::kAccentCyan);
         renderer.strokeWidth(1.5f);
         renderer.roundedRect(x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 3.0f);
         renderer.stroke();
         for (size_t i = 0; i < lines.size(); ++i)
            drawText(renderer, x + 4.0f, textBaselineForLine(y + 3.0f, static_cast<int>(i), font, 1.0f),
                     lines[i].c_str(), UITheme::kTextPrimary, font);
      }

      // ---------------------------------------------------------------------------------------
      // Cable re-drag from its input end
      // ---------------------------------------------------------------------------------------

      bool ModuleCanvas::beginCableRedragLocked(float worldX, float worldY)
      {
         int destId = -1;
         int destPort = -1;
         if (!findPortAt(worldX, worldY, false, destId, destPort))
            return false;
         // The newest cable into this input lifts off.
         for (int i = static_cast<int>(mConnections.size()) - 1; i >= 0; --i)
         {
            const Connection& conn = mConnections[static_cast<size_t>(i)];
            if (conn.destModuleId != destId || conn.destPortIndex != destPort)
               continue;
            mRedragOriginal = cableOf(conn);
            mConnections.erase(mConnections.begin() + i);
            publishAudioGraphSnapshotLocked();
            mRedragActive = true;
            mIsConnecting = true;
            mConnectSourceId = mRedragOriginal.sourceModuleId;
            mConnectSourcePort = mRedragOriginal.sourcePortIndex;
            mConnectTargetCompatible = true;
            return true;
         }
         return false;
      }

   } // namespace wasm
} // namespace bespoke
