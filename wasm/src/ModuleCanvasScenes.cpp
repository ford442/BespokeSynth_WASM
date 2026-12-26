/**
 * BespokeSynth WASM - Canvas side of the snapshots modules: capture, recall, slot edits, and the
 * slots as the engine gets them (AudioGraphSnapshot::sceneBanks)
 *
 * A recall made here sets every control the slot holds, as one undo step, and tells the engine with
 * a single ParamChange (kSceneRecallParam): the engine moves the sound there on its own clock,
 * quantized and morphed. A recall from a cable or a key happens in the engine alone and leaves the
 * patch's own values as they are.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/WasmPatchState.h"
#include "BespokeWasm/modules/SnapshotsModule.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         bool validSlot(int slot)
         {
            return slot >= 0 && slot < kMaxSceneSlots;
         }

         /** What the engine would hold for `value` of a control: in range, and whole where it counts in steps. */
         float sceneParamValue(const ParamDescriptor& param, float value)
         {
            const float clean = sanitizeParamValue(param, value);
            return param.kind == ParamKind::Float ? clean : std::round(clean);
         }
      }

      SnapshotsModule* ModuleCanvas::snapshotsLocked(int moduleId) const
      {
         const auto it = mModules.find(moduleId);
         return it != mModules.end() && it->second->getType() == "snapshots" ? static_cast<SnapshotsModule*>(it->second.get())
                                                                             : nullptr;
      }

      const WasmModuleAdapter* ModuleCanvas::sceneAdapterLocked(int moduleId) const
      {
         const auto it = mModules.find(moduleId);
         // The transport and the scale live outside the params block; a snapshots module is what recalls.
         if (it == mModules.end() || isPermanentLocked(moduleId) || it->second->isPlaceholder() ||
             it->second->getType() == "snapshots")
            return nullptr;
         return WasmModuleAdapterRegistry::instance().find(it->second->getType());
      }

      std::vector<int> ModuleCanvas::sceneModulesLocked(const SnapshotsModule& snapshots) const
      {
         std::vector<int> ids;
         const std::vector<int>& scope = snapshots.store().scope;
         for (const auto& [id, module] : mModules)
         {
            if (sceneAdapterLocked(id) && (scope.empty() || std::find(scope.begin(), scope.end(), id) != scope.end()))
               ids.push_back(id);
         }
         std::sort(ids.begin(), ids.end());
         return ids;
      }

      std::vector<std::string> ModuleCanvas::sceneLeftOutLocked(const SnapshotsModule& snapshots) const
      {
         std::vector<std::string> names;
         for (const int id : sceneModulesLocked(snapshots))
         {
            for (const ParamDescriptor& param : sceneAdapterLocked(id)->paramTable())
            {
               if (param.isAudio() && (param.flags & kParamRepublish) != 0)
                  names.push_back(mModules.at(id)->displayName() + " " + param.displayLabel());
            }
         }
         return names;
      }

      void ModuleCanvas::appendScenesLocked(AudioGraphSnapshot& snapshot) const
      {
         std::vector<int> banks;
         for (const auto& [id, module] : mModules)
         {
            if (module->getType() == "snapshots" && module->isEnabled())
               banks.push_back(id);
         }
         std::sort(banks.begin(), banks.end()); // the same order in every engine that runs this graph
         for (const int id : banks)
         {
            const auto node = std::find_if(snapshot.nodes.begin(), snapshot.nodes.end(), [id](const AudioGraphNode& n)
                                           {
                                              return n.id == id;
                                           });
            if (node == snapshot.nodes.end())
               continue;
            SceneBank bank;
            bank.moduleId = id;
            bank.nodeIndex = static_cast<int32_t>(node - snapshot.nodes.begin());
            bank.targets.begin = static_cast<uint32_t>(snapshot.sceneTargets.size());
            bank.valueBegin = static_cast<uint32_t>(snapshot.sceneValues.size());

            // One row per control any slot holds, by module then param id.
            std::map<std::pair<int, ParamId>, std::array<float, kMaxSceneSlots>> rows;
            const SceneStore& store = snapshotsLocked(id)->store();
            for (int s = 0; s < kMaxSceneSlots; ++s)
            {
               const SceneSlot& slot = store.slots[static_cast<size_t>(s)];
               if (slot.filled)
                  bank.filledSlots |= 1u << s;
               for (const auto& [moduleId, controls] : slot.values)
               {
                  // A module that is gone, or a control it no longer has, is skipped; the slot keeps it
                  // (undoing the delete brings it back).
                  const WasmModuleAdapter* adapter = sceneAdapterLocked(moduleId);
                  if (!adapter)
                     continue;
                  for (const auto& [name, value] : controls)
                  {
                     const ParamDescriptor* param = findParam(adapter->paramTable(), name);
                     if (!param || !param->isSceneParam())
                        continue;
                     const std::pair<int, ParamId> key{ moduleId, param->id };
                     if (rows.count(key) == 0)
                     {
                        if (rows.size() >= static_cast<size_t>(kMaxSceneTargets))
                           continue;
                        rows[key].fill(std::numeric_limits<float>::quiet_NaN());
                     }
                     rows[key][static_cast<size_t>(s)] = sceneParamValue(*param, value);
                  }
               }
            }
            for (const auto& [key, values] : rows)
            {
               SceneTarget target;
               target.moduleId = key.first;
               target.paramId = key.second;
               snapshot.sceneTargets.push_back(target);
               snapshot.sceneValues.insert(snapshot.sceneValues.end(), values.begin(), values.end());
            }
            bank.targets.count = static_cast<uint32_t>(rows.size());
            snapshot.sceneBanks.push_back(bank);
         }
      }

      bool ModuleCanvas::storeScenesLocked(int moduleId, const SceneStore& store)
      {
         return setModuleStringProperty(moduleId, "scenes", store.toJson());
      }

      int ModuleCanvas::captureScene(int moduleId, int slot)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(slot))
            return -1;
         SceneStore store = snapshots->store();
         SceneSlot& target = store.slots[static_cast<size_t>(slot)];
         target.filled = true;
         target.values.clear();
         int count = 0;
         int dropped = 0;
         for (const int id : sceneModulesLocked(*snapshots))
         {
            const Module& module = *mModules.at(id);
            for (const ParamDescriptor& param : sceneAdapterLocked(id)->paramTable())
            {
               if (!param.isSceneParam())
                  continue;
               if (count >= kMaxSceneTargets)
               {
                  ++dropped;
                  continue;
               }
               target.values[id][param.name] = sceneParamValue(param, module.getControlValue(param.name));
               ++count;
            }
         }
         if (dropped > 0 && mNoticeListener)
            mNoticeListener("A snapshot holds " + std::to_string(kMaxSceneTargets) + " controls: " + std::to_string(dropped) +
                            " left out. Limit it to a selection of modules.");
         storeScenesLocked(moduleId, store);
         snapshots->setRecalledSlot(slot);
         snapshots->setStoring(false);
         return count;
      }

      bool ModuleCanvas::recallScene(int moduleId, int slot)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(slot) || !snapshots->store().slots[static_cast<size_t>(slot)].filled)
            return false;
         const SceneSlot scene = snapshots->store().slots[static_cast<size_t>(slot)];
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         // A slot chosen by hand takes over from the XY pad. Sent before the recall, so the engine
         // holds the pad's position until the slot takes it from there.
         if (snapshots->getControlValue("pad") >= 0.5f)
         {
            snapshots->setControlValue("pad", 0.0f);
            group.children.push_back(UndoCommand::setControl(moduleId, "pad", 1.0f, 0.0f));
            syncModuleParamsLocked(moduleId);
         }
         std::vector<int> changed;
         for (const auto& [id, controls] : scene.values)
         {
            const WasmModuleAdapter* adapter = sceneAdapterLocked(id);
            if (!adapter)
               continue;
            Module& module = *mModules.at(id);
            for (const auto& [name, value] : controls)
            {
               const ParamDescriptor* param = findParam(adapter->paramTable(), name);
               if (!param || !param->isSceneParam())
                  continue;
               const float before = module.getControlValue(name);
               module.setControlValue(name, sceneParamValue(*param, value));
               const float after = module.getControlValue(name);
               if (before == after)
                  continue;
               group.children.push_back(UndoCommand::setControl(id, name, before, after));
               if (changed.empty() || changed.back() != id)
                  changed.push_back(id);
            }
         }
         snapshots->setRecalledSlot(slot);
         if (!sendSceneRecallLocked(moduleId, slot))
         {
            // No engine that knows the slots (none yet, or the module is bypassed): plain control changes.
            for (const int id : changed)
               syncModuleParamsLocked(id);
         }
         if (group.children.size() == 1)
            recordLocked(std::move(group.children.front()));
         else if (!group.children.empty())
            recordLocked(std::move(group));
         return true;
      }

      bool ModuleCanvas::sendSceneRecallLocked(int moduleId, int slot)
      {
         if (!mParamSink || !mPublishedAudioGraph || mParamMirror.size() != mPublishedAudioGraph->paramArena.size())
            return false;
         const AudioGraphSnapshot& graph = *mPublishedAudioGraph;
         const auto bank = std::find_if(graph.sceneBanks.begin(), graph.sceneBanks.end(), [moduleId](const SceneBank& b)
                                        {
                                           return b.moduleId == moduleId;
                                        });
         if (bank == graph.sceneBanks.end())
            return false;
         if (!sendParamChangeLocked(moduleId, kSceneRecallParam, static_cast<float>(slot)))
         {
            publishAudioGraphSnapshotLocked();
            return true;
         }
         // The engine takes every value of the slot for the controls' own: so does the mirror.
         auto& registry = WasmModuleAdapterRegistry::instance();
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         for (uint32_t t = 0; t < bank->targets.count; ++t)
         {
            const SceneTarget& target = graph.sceneTargets[bank->targets.begin + t];
            const float value =
            graph.sceneValues[static_cast<size_t>(bank->valueBegin) + static_cast<size_t>(t) * kMaxSceneSlots + static_cast<size_t>(slot)];
            const int nodeIndex = static_cast<size_t>(target.moduleId) < byModule.size() ? byModule[static_cast<size_t>(target.moduleId)] : -1;
            if (std::isnan(value) || nodeIndex < 0)
               continue;
            const AudioGraphNode& node = graph.nodes[static_cast<size_t>(nodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (!adapter || target.paramId >= adapter->paramTable().size())
               continue;
            uint8_t* params = mParamMirror.data() + node.paramOffset;
            writeParam(params, adapter->paramTable()[target.paramId], value);
            adapter->finalizeParams(params);
         }
         return true;
      }

      bool ModuleCanvas::clearScene(int moduleId, int slot)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(slot))
            return false;
         SceneStore store = snapshots->store();
         store.slots[static_cast<size_t>(slot)] = SceneSlot{};
         return storeScenesLocked(moduleId, store);
      }

      bool ModuleCanvas::copyScene(int moduleId, int from, int to)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(from) || !validSlot(to) || !snapshots->store().slots[static_cast<size_t>(from)].filled)
            return false;
         SceneStore store = snapshots->store();
         store.slots[static_cast<size_t>(to)] = store.slots[static_cast<size_t>(from)];
         return storeScenesLocked(moduleId, store);
      }

      bool ModuleCanvas::setSceneName(int moduleId, int slot, const std::string& name)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(slot))
            return false;
         SceneStore store = snapshots->store();
         std::string clean;
         for (const char c : name)
         {
            if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F)
               clean.push_back(c);
         }
         truncateUtf8(clean, kMaxSceneNameLength);
         store.slots[static_cast<size_t>(slot)].name = clean;
         return storeScenesLocked(moduleId, store);
      }

      bool ModuleCanvas::setSceneColor(int moduleId, int slot, int color)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots || !validSlot(slot))
            return false;
         SceneStore store = snapshots->store();
         store.slots[static_cast<size_t>(slot)].color = std::clamp(color, 0, kSceneColors - 1);
         return storeScenesLocked(moduleId, store);
      }

      bool ModuleCanvas::setSceneScope(int moduleId, const std::vector<int>& moduleIds)
      {
         Lock lock(mMutex);
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots)
            return false;
         SceneStore store = snapshots->store();
         store.scope.clear();
         for (const int id : moduleIds)
         {
            if (sceneAdapterLocked(id))
               store.scope.push_back(id);
         }
         return storeScenesLocked(moduleId, store);
      }

      ModuleCanvas::SceneInfo ModuleCanvas::sceneInfo(int moduleId) const
      {
         ReadLock lock(mMutex);
         SceneInfo info;
         const SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots)
            return info;
         info.valid = true;
         info.store = snapshots->store();
         info.active = snapshots->activeSlot();
         info.pending = snapshots->pendingSlot();
         info.progress = snapshots->morphProgress();
         info.leftOut = sceneLeftOutLocked(*snapshots);
         return info;
      }

      bool ModuleCanvas::handleScenePressLocked(int moduleId, float worldX, float worldY)
      {
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots)
            return false;
         if (snapshots->storeButtonAt(worldX, worldY))
         {
            snapshots->setStoring(!snapshots->isStoring());
            return true;
         }
         const int slot = snapshots->slotAt(worldX, worldY);
         if (slot < 0)
            return false;
         if (snapshots->isStoring() || !snapshots->store().slots[static_cast<size_t>(slot)].filled)
            captureScene(moduleId, slot);
         else
            recallScene(moduleId, slot);
         return true;
      }

      void ModuleCanvas::appendSceneMenuItemsLocked(std::vector<std::string>& items) const
      {
         const SnapshotsModule* snapshots = snapshotsLocked(mContextMenuModuleId);
         if (!snapshots)
            return;
         if (mContextMenuSlot >= 0)
         {
            const bool filled = snapshots->store().slots[static_cast<size_t>(mContextMenuSlot)].filled;
            if (filled)
               items.push_back("Slot: recall");
            items.push_back(filled ? "Slot: overwrite" : "Slot: capture");
            items.push_back("Slot: rename");
            items.push_back("Slot: next colour");
            if (filled)
               items.push_back("Slot: copy");
            if (mCopiedScene.filled)
               items.push_back("Slot: paste");
            if (filled)
               items.push_back("Slot: clear");
         }
         // The snapshots module itself is selected by the right-click; the rest of the selection counts.
         const bool others = std::any_of(mSelection.begin(), mSelection.end(), [this](int id)
                                         {
                                            return sceneAdapterLocked(id) != nullptr;
                                         });
         if (others)
            items.push_back("Capture only selected");
         if (!snapshots->store().scope.empty())
            items.push_back("Capture all modules");
      }

      bool ModuleCanvas::runSceneMenuItemLocked(int moduleId, const std::string& item)
      {
         SnapshotsModule* snapshots = snapshotsLocked(moduleId);
         if (!snapshots)
            return false;
         if (item == "Capture only selected")
            return setSceneScope(moduleId, mSelection);
         if (item == "Capture all modules")
            return setSceneScope(moduleId, {});
         const int slot = mContextMenuSlot;
         if (!validSlot(slot) || item.rfind("Slot: ", 0) != 0)
            return false;
         const SceneSlot& scene = snapshots->store().slots[static_cast<size_t>(slot)];
         if (item == "Slot: recall")
            recallScene(moduleId, slot);
         else if (item == "Slot: overwrite" || item == "Slot: capture")
            captureScene(moduleId, slot);
         else if (item == "Slot: rename")
         {
            mTextEditKind = TextEditKind::SceneName;
            mTextEditModuleId = moduleId;
            mTextEditSlot = slot;
            mTextEditBuffer = scene.name;
         }
         else if (item == "Slot: next colour")
            setSceneColor(moduleId, slot, (scene.color + 1) % kSceneColors);
         else if (item == "Slot: copy")
            mCopiedScene = scene;
         else if (item == "Slot: paste")
         {
            SceneStore store = snapshots->store();
            store.slots[static_cast<size_t>(slot)] = mCopiedScene;
            storeScenesLocked(moduleId, store);
         }
         else if (item == "Slot: clear")
            clearScene(moduleId, slot);
         return true;
      }

   } // namespace wasm
} // namespace bespoke
