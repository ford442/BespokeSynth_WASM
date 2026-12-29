/**
 * BespokeSynth WASM
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/ModuleFactory.h"
#include "BespokeWasm/PlaceholderModule.h"
#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/WasmParams.h"
#include "BespokeWasm/WasmPatchState.h"
#include "BespokeWasm/AudioProcessPlan.h"
#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include "BespokeWasm/PixelFont.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <utility>

namespace bespoke
{
   namespace wasm
   {
      ModuleCanvas::ModuleCanvas()
      {
         setSpawnMenuTypeHidden("script", true);
         // Create persistent Transport module
         auto transport = std::make_unique<TransportModule>(mNextModuleId++);
         transport->setPosition(20, 50);
         mTransport = transport.get();
         mZOrder.push_back(mTransport->getId());
         mModules[mTransport->getId()] = std::move(transport);

         // Create persistent Scale module
         auto scaleModule = std::make_unique<ScaleModule>(mNextModuleId++);
         scaleModule->setPosition(290, 50);
         mScaleModule = scaleModule.get();
         mZOrder.push_back(mScaleModule->getId());
         mModules[mScaleModule->getId()] = std::move(scaleModule);

         Lock lock(mMutex);
         seedDefaultMidiCcMapLocked();
         publishAudioGraphSnapshotLocked();
         printf("ModuleCanvas: Created with Transport and Scale modules\n");
      }

      int ModuleCanvas::createModule(const std::string& type, float x, float y)
      {
         Lock lock(mMutex);
         const int id = createModuleWithIdLocked(type, x, y, mNextModuleId);
         if (id >= 0 && mUndoSuppressDepth == 0)
         {
            UndoCommand command;
            command.kind = UndoCommand::Kind::AddModule;
            command.module = captureModuleLocked(*mModules[id]);
            recordLocked(std::move(command));
         }
         return id;
      }

      int ModuleCanvas::createModuleWithIdLocked(const std::string& type, float x, float y, int id)
      {
         if (id < 0 || mModules.count(id) != 0)
            return -1;
         auto module = ModuleFactory::instance().createModule(type, id);
         if (!module)
         {
            printf("ModuleCanvas: Unknown module type '%s'\n", type.c_str());
            return -1;
         }
         return installModuleLocked(std::move(module), x, y, id);
      }

      int ModuleCanvas::installModuleLocked(std::unique_ptr<Module> module, float x, float y, int id)
      {
         mNextModuleId = std::max(mNextModuleId, id + 1);
         module->setPosition(x, y);
         printf("ModuleCanvas: Created module '%s' (id=%d) at (%.1f, %.1f)\n",
                module->serializedType().c_str(), id, x, y);
         mModules[id] = std::move(module);
         mZOrder.erase(std::remove(mZOrder.begin(), mZOrder.end(), id), mZOrder.end());
         mZOrder.push_back(id);
         if (!mMidiMapFromPatch)
            seedDefaultMidiCcMapLocked();
         publishAudioGraphSnapshotLocked();
         return id;
      }

      int ModuleCanvas::createModuleOrPlaceholderLocked(const std::string& type, float x, float y, int id)
      {
         if (WasmModuleAdapterRegistry::instance().find(type))
            return createModuleWithIdLocked(type, x, y, id);
         if (id < 0 || mModules.count(id) != 0)
            return -1;
         // Never alias an unknown type onto another module: keep a labelled stub (ADR).
         printf("ModuleCanvas: '%s' is not in this build; loading a placeholder\n", type.c_str());
         return installModuleLocked(std::make_unique<PlaceholderModule>(id, type), x, y, id);
      }

      bool ModuleCanvas::isPlaceholderLocked(int moduleId) const
      {
         auto it = mModules.find(moduleId);
         return it != mModules.end() && it->second->isPlaceholder();
      }

      int ModuleCanvas::placeholderCount() const
      {
         ReadLock lock(mMutex);
         int count = 0;
         for (const auto& [id, module] : mModules)
            count += module->isPlaceholder() ? 1 : 0;
         return count;
      }

      void ModuleCanvas::refreshPlaceholderBadgesLocked()
      {
         for (const auto& [id, module] : mModules)
         {
            if (!module->isPlaceholder())
               continue;
            int kept = 0;
            for (const auto& cable : mDanglingConnections)
               kept += (cable.sourceModuleId == id || cable.destModuleId == id) ? 1 : 0;
            static_cast<PlaceholderModule*>(module.get())->setKeptCableCount(kept);
         }
      }

      void ModuleCanvas::deleteModule(int moduleId)
      {
         Lock lock(mMutex);
         // Don't allow deleting Transport or Scale
         if (mTransport && moduleId == mTransport->getId())
            return;
         if (mScaleModule && moduleId == mScaleModule->getId())
            return;
         auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return;

         if (mUndoSuppressDepth == 0)
            recordLocked(removeModuleCommandLocked(moduleId));
         deleteModuleLocked(moduleId);
      }

      void ModuleCanvas::deleteModuleLocked(int moduleId)
      {
         // Remove connections involving this module
         mConnections.erase(
         std::remove_if(mConnections.begin(), mConnections.end(),
                        [moduleId](const Connection& c)
                        {
                           return c.sourceModuleId == moduleId || c.destModuleId == moduleId;
                        }),
         mConnections.end());
         mDanglingConnections.erase(std::remove_if(mDanglingConnections.begin(), mDanglingConnections.end(),
                                                   [moduleId](const StateConnection& cable)
                                                   {
                                                      return cable.sourceModuleId == moduleId ||
                                                             cable.destModuleId == moduleId;
                                                   }),
                                    mDanglingConnections.end());
         mMidiCcMap.erase(std::remove_if(mMidiCcMap.begin(), mMidiCcMap.end(),
                                         [moduleId](const MidiCcBinding& binding)
                                         {
                                            return binding.moduleId == moduleId;
                                         }),
                          mMidiCcMap.end());
         if (mMidiLearnModuleId == moduleId)
            cancelMidiLearn();
         if (mDraggedModuleId == moduleId)
            mDraggedModuleId = -1;
         if (mControlModuleId == moduleId)
            mControlModuleId = -1;
         if (mContextMenuModuleId == moduleId)
            mContextMenuModuleId = -1;
         if (mTextEditModuleId == moduleId)
         {
            mTextEditKind = TextEditKind::None;
            mTextEditModuleId = -1;
         }
         if (mHoverModuleId == moduleId)
            mHoverModuleId = -1;
         mGroupDragStart.erase(moduleId);
         mSelection.erase(std::remove(mSelection.begin(), mSelection.end(), moduleId), mSelection.end());
         mZOrder.erase(std::remove(mZOrder.begin(), mZOrder.end(), moduleId), mZOrder.end());

         mModules.erase(moduleId);
         refreshPlaceholderBadgesLocked();
         printf("ModuleCanvas: Deleted module %d\n", moduleId);
         if (!mMidiMapFromPatch)
            seedDefaultMidiCcMapLocked();
         publishAudioGraphSnapshotLocked();
      }

      Module* ModuleCanvas::getModule(int moduleId)
      {
         Lock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it != mModules.end())
            return it->second.get();
         return nullptr;
      }

      const Module* ModuleCanvas::getModule(int moduleId) const
      {
         ReadLock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it != mModules.end())
            return it->second.get();
         return nullptr;
      }

      bool ModuleCanvas::controlScreenRect(int moduleId, const std::string& name, float& x, float& y, float& w,
                                           float& h) const
      {
         ReadLock lock(mMutex);
         const Module* module = getModule(moduleId);
         float worldX = 0.0f, worldY = 0.0f, worldW = 0.0f, worldH = 0.0f;
         // An empty name would match the body that has no control; a minimized module draws none.
         if (name.empty() || !module || module->isMinimized() ||
             !module->controlRect(name, worldX, worldY, worldW, worldH))
            return false;
         x = worldToScreenX(worldX);
         y = worldToScreenY(worldY);
         w = worldW * mScale;
         h = worldH * mScale;
         return true;
      }

      int ModuleCanvas::findFirstModuleOfType(const std::string& type) const
      {
         ReadLock lock(mMutex);
         for (const auto& [id, module] : mModules)
         {
            if (module->getType() == type)
               return id;
         }
         return -1;
      }

      std::vector<int> ModuleCanvas::moduleIdsOfType(const std::string& type) const
      {
         ReadLock lock(mMutex);
         std::vector<int> ids;
         for (const auto& [id, module] : mModules)
         {
            if (module->getType() == type)
               ids.push_back(id);
         }
         std::sort(ids.begin(), ids.end());
         return ids;
      }

      void ModuleCanvas::feedTaps(const TapBus* bus)
      {
         if (!bus)
            return;
         ReadLock lock(mMutex);
         // A stopped transport shows nothing, whether or not the backend still runs the engine.
         static const std::unique_ptr<ModuleTap> idle = std::make_unique<ModuleTap>();
         const bool playing = !mTransport || mTransport->isPlaying();
         for (const ModuleTap& tap : bus->taps)
         {
            if (tap.moduleId < 0)
               continue;
            const auto it = mModules.find(tap.moduleId);
            if (it == mModules.end() || !it->second->absorbTap(playing ? tap : *idle))
               continue;
            Lock edit(mMutex);
            syncModuleParamsLocked(tap.moduleId);
         }
      }

      bool ModuleCanvas::setModuleControlValue(int moduleId, const std::string& name, float value, bool recordUndo)
      {
         Lock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return false;
         const float before = it->second->getControlValue(name);
         it->second->setControlValue(name, value);
         const float after = it->second->getControlValue(name);
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(it->second->getType());
         const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), name) : nullptr;
         const bool transient = param && (param->flags & kParamTransient) != 0;
         if (recordUndo && before != after && !transient)
            recordLocked(UndoCommand::setControl(moduleId, name, before, after), true);
         syncModuleParamsLocked(moduleId);
         return true;
      }

      bool ModuleCanvas::getModuleControlValue(int moduleId, const std::string& name, float& value) const
      {
         ReadLock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return false;
         value = it->second->getControlValue(name);
         return true;
      }

      bool ModuleCanvas::setModuleStringProperty(int moduleId, const std::string& name, const std::string& value,
                                                 bool recordUndo)
      {
         Lock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return false;
         if (name == kNoteClipProperty && it->second->noteClip())
         {
            NoteClip clip;
            return noteClipFromText(value, clip) && setNoteClipLocked(moduleId, std::move(clip), recordUndo);
         }
         std::string before = it->second->getStringProperty(name);
         it->second->setStringProperty(name, value);
         // Compare what the module kept, not what was asked for: it may normalize the text.
         std::string after = it->second->getStringProperty(name);
         // Only properties that are saved with the patch are edits; "status" and the like are runtime state.
         const std::vector<std::string> persisted = it->second->stringPropertyNames();
         if (recordUndo && before != after && std::find(persisted.begin(), persisted.end(), name) != persisted.end())
            recordLocked(UndoCommand::setString(moduleId, name, std::move(before), std::move(after)));
         publishAudioGraphSnapshotLocked();
         return true;
      }

      bool ModuleCanvas::getModuleStringProperty(int moduleId, const std::string& name, std::string& value) const
      {
         ReadLock lock(mMutex);
         auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return false;
         value = it->second->getStringProperty(name);
         return true;
      }

      void ModuleCanvas::setScriptingEnabled(bool enabled)
      {
         Lock lock(mMutex);
         mScriptingEnabled = enabled;
         setSpawnMenuTypeHidden("script", !enabled);
      }

      bool ModuleCanvas::isScriptingEnabled() const
      {
         ReadLock lock(mMutex);
         return mScriptingEnabled;
      }

      bool ModuleCanvas::hasOutgoingConnection(int moduleId) const
      {
         ReadLock lock(mMutex);
         return std::any_of(mConnections.begin(), mConnections.end(),
                            [moduleId](const Connection& conn)
                            {
                               return conn.sourceModuleId == moduleId;
                            });
      }

      void ModuleCanvas::setNoticeListener(NoticeListener listener)
      {
         Lock lock(mMutex);
         mNoticeListener = std::move(listener);
      }

      bool ModuleCanvas::connectModules(int sourceId, int sourcePort, int destId, int destPort)
      {
         Lock lock(mMutex);
         const UndoConnection cable = defaultCableLocked(sourceId, sourcePort, destId, destPort);
         if (!connectLocked(cable))
            return false;
         recordLocked(UndoCommand::cable(UndoCommand::Kind::Connect, cable));
         return true;
      }

      UndoConnection ModuleCanvas::defaultCableLocked(int sourceId, int sourcePort, int destId, int destPort) const
      {
         UndoConnection cable{ sourceId, sourcePort, destId, destPort };
         cable.modDepth = kDefaultModDepth;
         cable.modBipolar = true;
         const auto sourceIt = mModules.find(sourceId);
         if (sourceIt == mModules.end())
            return cable;
         if (const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(sourceIt->second->getType()))
         {
            const auto outputs = adapter->outputPorts();
            if (sourcePort >= 0 && sourcePort < static_cast<int>(outputs.size()))
               cable.modBipolar = !outputs[static_cast<size_t>(sourcePort)].unipolar;
         }
         return cable;
      }

      UndoConnection ModuleCanvas::cableOf(const Connection& conn)
      {
         UndoConnection cable{ conn.sourceModuleId, conn.sourcePortIndex, conn.destModuleId, conn.destPortIndex };
         cable.modDepth = conn.modDepth;
         cable.modBipolar = conn.modBipolar;
         cable.modCurve = conn.modCurve;
         return cable;
      }

      bool ModuleCanvas::connectLocked(int sourceId, int sourcePort, int destId, int destPort)
      {
         return connectLocked(defaultCableLocked(sourceId, sourcePort, destId, destPort));
      }

      bool ModuleCanvas::connectLocked(const UndoConnection& cable)
      {
         const int sourceId = cable.sourceModuleId;
         const int sourcePort = cable.sourcePortIndex;
         const int destId = cable.destModuleId;
         const int destPort = cable.destPortIndex;
         if (!portsAreCompatible(sourceId, sourcePort, destId, destPort))
         {
            printf("ModuleCanvas: Rejected incompatible connection %d:%d -> %d:%d\n",
                   sourceId, sourcePort, destId, destPort);
            return false;
         }
         for (const auto& existing : mConnections)
         {
            if (existing.sourceModuleId == sourceId && existing.sourcePortIndex == sourcePort &&
                existing.destModuleId == destId && existing.destPortIndex == destPort)
               return false;
         }

         Connection conn;
         conn.sourceModuleId = sourceId;
         conn.sourcePortIndex = sourcePort;
         conn.destModuleId = destId;
         conn.destPortIndex = destPort;
         conn.modDepth = std::isfinite(cable.modDepth) ? std::clamp(cable.modDepth, -1.0f, 1.0f) : kDefaultModDepth;
         conn.modBipolar = cable.modBipolar;
         conn.modCurve = cable.modCurve;

         // Color based on port type
         const Module* srcMod = std::as_const(*this).getModule(sourceId);
         if (srcMod && sourcePort < static_cast<int>(srcMod->getOutputs().size()))
         {
            switch (srcMod->getOutputs()[sourcePort].type)
            {
               case PortType::Audio:
                  conn.color = Color(0.3f, 0.7f, 0.9f, 0.9f);
                  break;
               case PortType::Note:
                  conn.color = Color(0.9f, 0.7f, 0.3f, 0.9f);
                  break;
               case PortType::Pulse:
                  conn.color = Color(0.9f, 0.3f, 0.3f, 0.9f);
                  break;
               case PortType::Modulation:
                  conn.color = Color(0.5f, 0.9f, 0.4f, 0.9f);
                  break;
            }
         }
         else
         {
            conn.color = Color(0.5f, 0.5f, 0.55f, 0.9f);
         }

         mConnections.push_back(conn);
         printf("ModuleCanvas: Connected %d:%d -> %d:%d\n", sourceId, sourcePort, destId, destPort);
         publishAudioGraphSnapshotLocked();
         return true;
      }

      void ModuleCanvas::disconnectModules(int sourceId, int destId)
      {
         Lock lock(mMutex);
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         for (const auto& conn : mConnections)
         {
            if (conn.sourceModuleId == sourceId && conn.destModuleId == destId)
               group.children.push_back(UndoCommand::cable(UndoCommand::Kind::Disconnect, cableOf(conn)));
         }
         mConnections.erase(
         std::remove_if(mConnections.begin(), mConnections.end(),
                        [sourceId, destId](const Connection& c)
                        {
                           return c.sourceModuleId == sourceId && c.destModuleId == destId;
                        }),
         mConnections.end());
         if (group.children.size() == 1)
            recordLocked(std::move(group.children.front()));
         else if (!group.children.empty())
            recordLocked(std::move(group));
         publishAudioGraphSnapshotLocked();
      }

      bool ModuleCanvas::portsAreCompatible(int sourceId, int sourcePort, int destId, int destPort) const
      {
         auto sourceIt = mModules.find(sourceId);
         auto destIt = mModules.find(destId);
         if (sourceIt == mModules.end() || destIt == mModules.end() || sourceId == destId ||
             sourcePort < 0 || destPort < 0)
            return false;

         auto& registry = WasmModuleAdapterRegistry::instance();
         const WasmModuleAdapter* sourceAdapter = registry.find(sourceIt->second->getType());
         const WasmModuleAdapter* destAdapter = registry.find(destIt->second->getType());
         if (!sourceAdapter || !destAdapter)
            return false;

         const auto outputs = sourceAdapter->outputPorts();
         if (sourcePort >= static_cast<int>(outputs.size()))
            return false;
         const PortType sourceType = outputs[static_cast<size_t>(sourcePort)].type;
         // A control signal: a Mod output, or an Audio output used as one.
         const bool signal = sourceType == PortType::Modulation || sourceType == PortType::Audio;
         if (isParamPort(destPort))
         {
            const ParamTable table = destAdapter->paramTable();
            const ParamId id = paramIdOfPort(destPort);
            return signal && id < table.size() && table[id].isModulatable();
         }
         const auto inputs = destAdapter->inputPorts();
         if (destPort >= static_cast<int>(inputs.size()))
            return false;
         const PortType destType = inputs[static_cast<size_t>(destPort)].type;
         return sourceType == destType || (signal && destType == PortType::Modulation);
      }

      bool ModuleCanvas::findPortAt(float worldX, float worldY, bool output, int& moduleId, int& portIndex) const
      {
         const float hitRadius = Module::kPortRadius + 4.0f;
         // Topmost module first, as for every other hit test.
         for (auto zit = mZOrder.rbegin(); zit != mZOrder.rend(); ++zit)
         {
            const auto it = mModules.find(*zit);
            if (it == mModules.end())
               continue;
            const Module& module = *it->second;
            const auto& ports = output ? module.getOutputs() : module.getInputs();
            const float portX = module.portWorldX(output);
            // A minimized module's ports share one point: it stands for the first port.
            const size_t count = module.isMinimized() ? std::min<size_t>(ports.size(), 1) : ports.size();
            for (size_t index = 0; index < count; ++index)
            {
               const float dx = worldX - portX;
               const float dy = worldY - module.portWorldY(static_cast<int>(index));
               if (dx * dx + dy * dy <= hitRadius * hitRadius)
               {
                  moduleId = module.getId();
                  portIndex = static_cast<int>(index);
                  return true;
               }
            }
         }
         return false;
      }

      bool ModuleCanvas::cableScreenEnds(const Connection& conn, float& x1, float& y1, float& x2, float& y2) const
      {
         const auto sourceIt = mModules.find(conn.sourceModuleId);
         const auto destIt = mModules.find(conn.destModuleId);
         if (sourceIt == mModules.end() || destIt == mModules.end())
            return false;
         const Module& source = *sourceIt->second;
         const Module& dest = *destIt->second;
         x1 = worldToScreenX(source.portWorldX(true));
         y1 = worldToScreenY(source.portWorldY(conn.sourcePortIndex));
         if (isParamPort(conn.destPortIndex))
         {
            // Onto a control: the left end of the control (the title bar while minimized or hidden).
            float cx = dest.getX(), cy = dest.getY() + Module::kTitleBarHeight * 0.5f, cw = 0.0f, ch = 0.0f;
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(dest.getType());
            const ParamTable table = adapter ? adapter->paramTable() : ParamTable{};
            const ParamId id = paramIdOfPort(conn.destPortIndex);
            if (!dest.isMinimized() && id < table.size() && dest.controlRect(table[id].name, cx, cy, cw, ch))
            {
               cy += ch * 0.5f;
               float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
               if (dest.controlTrack(table[id].name, tx, ty, tw, th))
                  cy = ty + th * 0.5f; // on a slider's track, under its name
               // A control away from the left edge (a knob in its grid, the right column of a long
               // panel): the cable ends on the module's edge, level with it, where it crosses no
               // other control. The ring or the range bar says which one it moves.
               float knobX = 0.0f, knobY = 0.0f, knobR = 0.0f;
               if (dest.controlKnob(table[id].name, knobX, knobY, knobR))
               {
                  cx = dest.getX();
                  cy = knobY;
               }
               else if (cx > dest.getX() + 2.0f * SliderPanelModule::kSidePad)
                  cx = dest.getX();
            }
            x2 = worldToScreenX(cx);
            y2 = worldToScreenY(cy);
            return true;
         }
         x2 = worldToScreenX(dest.portWorldX(false));
         y2 = worldToScreenY(dest.portWorldY(conn.destPortIndex));
         return true;
      }

      int ModuleCanvas::connectionAtScreenLocked(float screenX, float screenY) const
      {
         // The curve as drawn (CableCurve), within a few pixels of its centre line; newest cable on top.
         const float threshold = std::max(6.0f, 3.0f * mScale);
         for (int i = static_cast<int>(mConnections.size()) - 1; i >= 0; --i)
         {
            float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
            if (!cableScreenEnds(mConnections[static_cast<size_t>(i)], x1, y1, x2, y2))
               continue;
            if (CableCurve(x1, y1, x2, y2, kCableSag).distanceTo(screenX, screenY) <= threshold)
               return i;
         }
         return -1;
      }

      bool ModuleCanvas::removeConnectionAt(float screenX, float screenY)
      {
         const int index = connectionAtScreenLocked(screenX, screenY);
         if (index < 0)
            return false;
         const Connection& conn = mConnections[static_cast<size_t>(index)];
         recordLocked(UndoCommand::cable(UndoCommand::Kind::Disconnect, cableOf(conn)));
         mConnections.erase(mConnections.begin() + index);
         return true;
      }

      ModuleCanvas::StateSnapshot ModuleCanvas::createStateSnapshot() const
      {
         ReadLock lock(mMutex);

         StateSnapshot snapshot;
         snapshot.schemaVersion = kPatchSchemaVersion;
         snapshot.transportBPM = mTransport ? mTransport->getBPM() : 120.0f;
         snapshot.transportPlaying = mTransport && mTransport->isPlaying();
         snapshot.offsetX = mOffsetX;
         snapshot.offsetY = mOffsetY;
         snapshot.scale = mScale;
         snapshot.midiCcMap = mMidiCcMap;
         snapshot.midiNoteChannel = mMidiNoteChannel;
         snapshot.pins = pins();
         snapshot.modules.reserve(mModules.size());
         snapshot.connections.reserve(mConnections.size());

         // Modules in drawing order, so a reload stacks them the same way.
         for (const int id : mZOrder)
         {
            const auto found = mModules.find(id);
            if (found == mModules.end())
               continue;
            const auto& module = found->second;
            StateModule stateModule;
            stateModule.id = id;
            stateModule.type = module->serializedType();
            stateModule.x = module->getX();
            stateModule.y = module->getY();
            stateModule.minimized = module->isMinimized();
            stateModule.enabled = module->isEnabled();
            stateModule.title = module->getTitle();
            stateModule.controls = savedControlMap(*module);
            stateModule.extras = moduleStringMap(*module);
            snapshot.modules.push_back(stateModule);
         }

         for (const auto& conn : mConnections)
            snapshot.connections.push_back(cableOf(conn));
         snapshot.connections.insert(snapshot.connections.end(), mDanglingConnections.begin(),
                                     mDanglingConnections.end());

         return snapshot;
      }

      bool ModuleCanvas::applyStateSnapshot(const StateSnapshot& snapshot)
      {
         Lock lock(mMutex);
         UndoSuppressor suppress(mUndoSuppressDepth);
         std::unordered_map<int, int> idMap;
         std::vector<int> loadOrder;
         mMidiMapFromPatch = true;
         mSelection.clear();
         closeContextMenu();
         mTextEditKind = TextEditKind::None;
         cancelMidiLearn();

         clearUserModules();
         setViewTransform(snapshot.offsetX, snapshot.offsetY, snapshot.scale);
         if (mScaleModule)
         {
            // A patch without Scala extras is 12-TET.
            for (const char* key : { "scl", "sclName", "kbm", "kbmName" })
               mScaleModule->setStringProperty(key, "");
         }

         auto& registry = WasmModuleAdapterRegistry::instance();
         if (mTransport)
         {
            float bpm = snapshot.transportBPM;
            if (const WasmModuleAdapter* adapter = registry.find("transport"))
            {
               if (const ParamDescriptor* param = findParam(adapter->paramTable(), "bpm"))
                  bpm = sanitizeParamValue(*param, bpm);
            }
            mTransport->setBPM(bpm);
            mTransport->setPlaying(snapshot.transportPlaying);
         }

         for (const auto& stateModule : snapshot.modules)
         {
            Module* module = nullptr;
            int newId = -1;

            if (stateModule.type == "transport")
            {
               module = mTransport;
               newId = module ? module->getId() : -1;
            }
            else if (stateModule.type == "scale")
            {
               module = mScaleModule;
               newId = module ? module->getId() : -1;
            }
            else
            {
               newId = createModuleOrPlaceholderLocked(stateModule.type, stateModule.x, stateModule.y, mNextModuleId);
               module = getModule(newId);
            }

            if (!module || newId < 0)
               continue;

            idMap[stateModule.id] = newId;
            applyStateModuleLocked(*module, stateModule);
            loadOrder.push_back(newId);
         }

         for (const auto& stateConn : snapshot.connections)
         {
            auto srcIt = idMap.find(stateConn.sourceModuleId);
            auto dstIt = idMap.find(stateConn.destModuleId);
            if (srcIt == idMap.end() || dstIt == idMap.end())
               continue;
            StateConnection cable = stateConn;
            cable.sourceModuleId = srcIt->second;
            cable.destModuleId = dstIt->second;
            if (isPlaceholderLocked(srcIt->second) || isPlaceholderLocked(dstIt->second))
            {
               mDanglingConnections.push_back(cable);
               continue;
            }
            if (connectLocked(cable))
               recordLocked(UndoCommand::cable(UndoCommand::Kind::Connect, cable));
         }
         refreshPlaceholderBadgesLocked();
         for (const auto& [id, module] : mModules)
         {
            if (SnapshotsModule* snapshots = snapshotsLocked(id))
               snapshots->remapModules(idMap, false);
         }
         mPins.clear();
         for (PerformancePin pin : snapshot.pins)
         {
            const auto id = idMap.find(pin.moduleId);
            if (id == idMap.end() || mPins.size() >= kMaxPerformancePins)
               continue;
            pin.moduleId = id->second;
            if (isPinnableLocked(pin.moduleId, pin.control) && !isPinned(pin.moduleId, pin.control))
               mPins.push_back(std::move(pin));
         }

         // Stack modules in the order the patch lists them (its saved z-order); anything it does
         // not mention (Transport / Scale in an old patch) stays underneath.
         std::vector<int> zOrder;
         for (const int id : mZOrder)
         {
            if (std::find(loadOrder.begin(), loadOrder.end(), id) == loadOrder.end())
               zOrder.push_back(id);
         }
         for (const int id : loadOrder)
         {
            if (mModules.count(id) && std::find(zOrder.begin(), zOrder.end(), id) == zOrder.end())
               zOrder.push_back(id);
         }
         mZOrder = std::move(zOrder);

         mMidiNoteChannel = snapshot.midiNoteChannel;
         mMidiCcMap.clear();
         for (auto binding : snapshot.midiCcMap)
         {
            auto idIt = idMap.find(binding.moduleId);
            if (idIt == idMap.end())
               continue;
            binding.moduleId = idIt->second;
            mMidiCcMap.push_back(std::move(binding));
         }

         mUndoStack.clear();
         mClipTakes.clear();
         mClipsRecord = false;
         publishAudioGraphSnapshotLocked();
         return true;
      }

      void ModuleCanvas::applyStateModuleLocked(Module& module, const StateModule& stateModule)
      {
         module.setPosition(stateModule.x, stateModule.y);
         module.setMinimized(stateModule.minimized);
         module.setEnabled(stateModule.enabled);
         std::string title = stateModule.title;
         truncateUtf8(title, kMaxModuleTitleLength);
         module.setTitle(title);

         // A loaded control is untrusted: bring it into its descriptor's range before any module
         // code (index math, DSP setup) sees it. Controls without a descriptor (a placeholder's
         // preserved ones) only have to be finite.
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(stateModule.type);
         for (const auto& [name, value] : stateModule.controls)
         {
            const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), name) : nullptr;
            if (param && (param->flags & kParamTransient) != 0)
               continue;
            if (param)
               module.setControlValue(name, sanitizeParamValue(*param, value));
            else if (std::isfinite(value))
               module.setControlValue(name, value);
         }
         for (const auto& [name, value] : stateModule.extras)
            module.setStringProperty(name, value);
      }

      void ModuleCanvas::zoom(float factor, float centerX, float centerY)
      {
         Lock lock(mMutex);
         if (!(factor > 0.0f) || !std::isfinite(factor))
            return;
         // The anchor is a screen point; the world starts below the canvas title bar.
         const float anchorY = centerY - kTitleBarHeight;
         const float worldCenterX = screenToWorldX(centerX);
         const float worldCenterY = screenToWorldY(anchorY);

         mScale = std::max(kMinScale, std::min(kMaxScale, mScale * factor));

         // Keep the world point under the anchor where it was.
         mOffsetX = centerX / mScale - worldCenterX;
         mOffsetY = anchorY / mScale - worldCenterY;
         mViewMoveFrames = kViewSettleFrames;
      }

      float ModuleCanvas::screenToWorldX(float screenX) const
      {
         return screenX / mScale - mOffsetX;
      }

      float ModuleCanvas::screenToWorldY(float screenY) const
      {
         return screenY / mScale - mOffsetY;
      }

      void ModuleCanvas::setOutputMeter(float peakLeft, float peakRight)
      {
         // Pulled once per drawn frame; whether the meter still moves is Module::wantsLiveFrames.
         ReadLock lock(mMutex);
         for (auto& [id, module] : mModules)
         {
            if (module->getType() == "output")
            {
               module->setControlValue("meterL", peakLeft);
               module->setControlValue("meterR", peakRight);
               break;
            }
         }
      }

      void ModuleCanvas::clearUserModules()
      {
         Lock lock(mMutex);
         mRoll->close();
         UndoSuppressor suppress(mUndoSuppressDepth);
         std::vector<int> toDelete;
         for (const auto& [id, module] : mModules)
         {
            if (mTransport && id == mTransport->getId())
               continue;
            if (mScaleModule && id == mScaleModule->getId())
               continue;
            toDelete.push_back(id);
         }
         for (int id : toDelete)
            deleteModule(id);
      }

      void ModuleCanvas::setViewTransform(float offsetX, float offsetY, float scale)
      {
         Lock lock(mMutex);
         mOffsetX = offsetX;
         mOffsetY = offsetY;
         mScale = std::isfinite(scale) ? std::max(kMinScale, std::min(kMaxScale, scale)) : 1.0f;
      }

   } // namespace wasm
} // namespace bespoke
