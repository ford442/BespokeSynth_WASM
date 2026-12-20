/**
 * BespokeSynth WASM - Canvas per-parameter modulation (cables onto controls)
 *
 * A modulation cable is an ordinary Connection whose destination port is paramPort(id). Its depth
 * travels to the engine as a ParamChange (kModDepthParamBase + the cable's ordinal among the cables
 * onto the same module's controls), so dragging it never republishes the graph.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         /** The control's port on `module`, or -1 when it has no audio control by that name. */
         int controlPort(const Module& module, const std::string& control)
         {
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(module.getType());
            if (!adapter)
               return -1;
            const ParamDescriptor* param = findParam(adapter->paramTable(), control);
            return param && param->isAudio() ? paramPort(param->id) : -1;
         }
      }

      int ModuleCanvas::findModulationLocked(int sourceId, int sourcePort, int destId, const std::string& control) const
      {
         const auto dest = mModules.find(destId);
         if (dest == mModules.end())
            return -1;
         const int port = controlPort(*dest->second, control);
         for (size_t i = 0; i < mConnections.size() && port >= 0; ++i)
         {
            const Connection& conn = mConnections[i];
            if (conn.sourceModuleId == sourceId && conn.sourcePortIndex == sourcePort && conn.destModuleId == destId &&
                conn.destPortIndex == port)
               return static_cast<int>(i);
         }
         return -1;
      }

      bool ModuleCanvas::connectModulation(int sourceId, int sourcePort, int destId, const std::string& control, float depth)
      {
         Lock lock(mMutex);
         const auto dest = mModules.find(destId);
         if (dest == mModules.end())
            return false;
         const int port = controlPort(*dest->second, control);
         if (port < 0)
            return false;
         UndoConnection cable = defaultCableLocked(sourceId, sourcePort, destId, port);
         cable.modDepth = depth;
         if (!connectLocked(cable))
            return false;
         recordLocked(UndoCommand::cable(UndoCommand::Kind::Connect, cable));
         return true;
      }

      bool ModuleCanvas::sendModulationDepthLocked(const Connection& conn)
      {
         if (!mParamSink || !mPublishedAudioGraph)
            return false;
         const AudioGraphSnapshot& graph = *mPublishedAudioGraph;
         // The cable's ordinal among the published cables onto this module's controls.
         int ordinal = 0;
         bool found = false;
         for (const AudioGraphConnection& published : graph.connections)
         {
            if (published.destModuleId != conn.destModuleId || !isParamPort(published.destPortIndex))
               continue;
            if (published.sourceModuleId == conn.sourceModuleId && published.sourcePortIndex == conn.sourcePortIndex &&
                published.destPortIndex == conn.destPortIndex)
            {
               found = true;
               break;
            }
            ++ordinal;
         }
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         const int nodeIndex = conn.destModuleId >= 0 && static_cast<size_t>(conn.destModuleId) < byModule.size()
                               ? byModule[static_cast<size_t>(conn.destModuleId)]
                               : -1;
         const PlanRange routes = graph.processPlan.paramRoutesOfNode(nodeIndex);
         if (!found || ordinal >= static_cast<int>(routes.count) || ordinal >= kMaxModRoutesPerModule ||
             routes.begin + static_cast<uint32_t>(ordinal) >= mRouteDepthMirror.size())
            return false;
         const float depth = std::clamp(conn.modDepth, -1.0f, 1.0f);
         if (!sendParamChangeLocked(conn.destModuleId, static_cast<ParamId>(kModDepthParamBase + ordinal), depth))
            return false;
         mRouteDepthMirror[routes.begin + static_cast<uint32_t>(ordinal)] = depth;
         return true;
      }

      bool ModuleCanvas::setModulationDepth(int sourceId,
                                            int sourcePort,
                                            int destId,
                                            const std::string& control,
                                            float depth,
                                            bool recordUndo)
      {
         Lock lock(mMutex);
         const int index = findModulationLocked(sourceId, sourcePort, destId, control);
         if (index < 0 || !std::isfinite(depth))
            return false;
         Connection& conn = mConnections[static_cast<size_t>(index)];
         const float clamped = std::clamp(depth, -1.0f, 1.0f);
         if (clamped == conn.modDepth)
            return true;
         if (recordUndo)
         {
            UndoCommand command;
            command.kind = UndoCommand::Kind::SetModulation;
            command.connection = cableOf(conn);
            command.before = conn.modDepth;
            command.after = clamped;
            command.beforeBipolar = conn.modBipolar;
            command.afterBipolar = conn.modBipolar;
            // One step per drag: later changes to the same cable within the gesture fold into it.
            recordLocked(std::move(command), true);
         }
         conn.modDepth = clamped;
         if (!sendModulationDepthLocked(conn))
            publishAudioGraphSnapshotLocked();
         return true;
      }

      bool ModuleCanvas::setModulationBipolar(int sourceId, int sourcePort, int destId, const std::string& control, bool bipolar)
      {
         Lock lock(mMutex);
         const int index = findModulationLocked(sourceId, sourcePort, destId, control);
         if (index < 0)
            return false;
         Connection& conn = mConnections[static_cast<size_t>(index)];
         if (conn.modBipolar == bipolar)
            return true;
         UndoCommand command;
         command.kind = UndoCommand::Kind::SetModulation;
         command.connection = cableOf(conn);
         command.before = conn.modDepth;
         command.after = conn.modDepth;
         command.beforeBipolar = conn.modBipolar;
         command.afterBipolar = bipolar;
         recordLocked(std::move(command));
         conn.modBipolar = bipolar;
         publishAudioGraphSnapshotLocked();
         return true;
      }

      std::vector<ModuleCanvas::ModulationInfo> ModuleCanvas::modulationsOf(int moduleId, const std::string& control) const
      {
         Lock lock(mMutex);
         std::vector<ModulationInfo> result;
         const auto module = mModules.find(moduleId);
         if (module == mModules.end())
            return result;
         const int port = controlPort(*module->second, control);
         for (const Connection& conn : mConnections)
         {
            if (port >= 0 && conn.destModuleId == moduleId && conn.destPortIndex == port)
               result.push_back({ conn.sourceModuleId, conn.sourcePortIndex, conn.modDepth, conn.modBipolar });
         }
         return result;
      }

   } // namespace wasm
} // namespace bespoke
