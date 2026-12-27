/**
 * BespokeSynth WASM - Performance view state: pinned controls, and the canvas lock
 *
 * The page itself is DOM (src/ui/performanceView.ts). The canvas keeps what belongs to the patch,
 * the list of pinned controls in the order they are shown, and refuses gestures while the page is
 * open, so nothing gets rewired on stage.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      bool ModuleCanvas::isPinnableLocked(int moduleId, const std::string& control) const
      {
         const auto it = mModules.find(moduleId);
         const WasmModuleAdapter* adapter =
         it != mModules.end() ? WasmModuleAdapterRegistry::instance().find(it->second->getType()) : nullptr;
         const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), control) : nullptr;
         return param && param->display != ParamDisplay::Hidden && param->kind != ParamKind::Mask16;
      }

      void ModuleCanvas::changePinsLocked(std::vector<PerformancePin> pins)
      {
         if (pins == mPins)
            return;
         UndoCommand command;
         command.kind = UndoCommand::Kind::SetPins;
         command.pinsBefore = mPins;
         command.pinsAfter = pins;
         mPins = std::move(pins);
         recordLocked(std::move(command));
      }

      bool ModuleCanvas::isPinned(int moduleId, const std::string& control) const
      {
         ReadLock lock(mMutex);
         return std::any_of(mPins.begin(), mPins.end(), [&](const PerformancePin& pin)
                            {
                               return pin.moduleId == moduleId && pin.control == control;
                            });
      }

      bool ModuleCanvas::setPinned(int moduleId, const std::string& control, bool pinned)
      {
         Lock lock(mMutex);
         if (isPinned(moduleId, control) == pinned)
            return true;
         std::vector<PerformancePin> pins = mPins;
         if (!pinned)
         {
            pins.erase(std::remove_if(pins.begin(), pins.end(),
                                      [&](const PerformancePin& pin)
                                      {
                                         return pin.moduleId == moduleId && pin.control == control;
                                      }),
                       pins.end());
         }
         else
         {
            if (!isPinnableLocked(moduleId, control) || pins.size() >= kMaxPerformancePins)
               return false;
            pins.push_back({ moduleId, control, false });
         }
         changePinsLocked(std::move(pins));
         return true;
      }

      std::vector<PerformancePin> ModuleCanvas::pins() const
      {
         ReadLock lock(mMutex);
         // A pin whose module was deleted waits for an undo; it is not shown and not saved.
         std::vector<PerformancePin> shown;
         for (const PerformancePin& pin : mPins)
         {
            if (isPinnableLocked(pin.moduleId, pin.control))
               shown.push_back(pin);
         }
         return shown;
      }

      bool ModuleCanvas::movePin(int from, int to)
      {
         Lock lock(mMutex);
         std::vector<PerformancePin> shown = pins();
         const int count = static_cast<int>(shown.size());
         if (from < 0 || from >= count || to < 0 || to >= count)
            return false;
         const PerformancePin moved = shown[static_cast<size_t>(from)];
         shown.erase(shown.begin() + from);
         shown.insert(shown.begin() + to, moved);
         changePinsLocked(std::move(shown));
         return true;
      }

      bool ModuleCanvas::setPinWide(int index, bool wide)
      {
         Lock lock(mMutex);
         std::vector<PerformancePin> shown = pins();
         if (index < 0 || index >= static_cast<int>(shown.size()))
            return false;
         shown[static_cast<size_t>(index)].wide = wide;
         changePinsLocked(std::move(shown));
         return true;
      }

      void ModuleCanvas::setLocked(bool locked)
      {
         Lock lock(mMutex);
         if (locked && !mLocked)
         {
            cancelPointerInteraction();
            closeSpawnMenu();
            closeContextMenu();
            cancelMidiLearn();
            mTextEditKind = TextEditKind::None;
            mTextEditModuleId = -1;
         }
         mLocked = locked;
      }

      bool ModuleCanvas::isLocked() const
      {
         ReadLock lock(mMutex);
         return mLocked;
      }

   } // namespace wasm
} // namespace bespoke
