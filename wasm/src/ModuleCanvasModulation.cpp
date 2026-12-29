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
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         /** Type of output `port` of `module` (Audio when the adapter does not say). */
         PortType outputTypeOf(const Module& module, int port)
         {
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(module.getType());
            if (!adapter)
               return PortType::Audio;
            const auto outputs = adapter->outputPorts();
            return port >= 0 && port < static_cast<int>(outputs.size()) ? outputs[static_cast<size_t>(port)].type
                                                                        : PortType::Audio;
         }

         const ParamDescriptor* audioParamOf(const Module& module, const std::string& control)
         {
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(module.getType());
            const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), control) : nullptr;
            return param && param->isModulatable() ? param : nullptr;
         }

         /** The live-value mark: the cable's colour, lifted toward white so it reads on the bar. */
         Color mixLive(const Color& cable)
         {
            return Color(cable.r + (1.0f - cable.r) * 0.45f, cable.g + (1.0f - cable.g) * 0.45f,
                         cable.b + (1.0f - cable.b) * 0.45f, 1.0f);
         }

         /** Where `value` sits on the control's slider, 0..1 (log controls by octave). */
         float sliderPosition(const ParamDescriptor& param, float value)
         {
            const float range = param.maxValue - param.minValue;
            if (range <= 0.0f)
               return 0.0f;
            float t = (value - param.minValue) / range;
            if (param.logarithmic && param.minValue > 0.0f)
               t = std::log(std::max(value, param.minValue) / param.minValue) / std::log(param.maxValue / param.minValue);
            return std::clamp(t, 0.0f, 1.0f);
         }
      }

      int ModuleCanvas::controlPortOf(const Module& module, const std::string& control)
      {
         const ParamDescriptor* param = audioParamOf(module, control);
         return param ? paramPort(param->id) : -1;
      }

      int ModuleCanvas::findModulationLocked(int sourceId, int sourcePort, int destId, const std::string& control) const
      {
         const auto dest = mModules.find(destId);
         if (dest == mModules.end())
            return -1;
         const int port = controlPortOf(*dest->second, control);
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
         const int port = controlPortOf(*dest->second, control);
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
            UndoCommand command = UndoCommand::modulation(cableOf(conn));
            command.after = clamped;
            // One step per drag: later changes to the same cable within the gesture fold into it.
            recordLocked(std::move(command), true);
         }
         applyModulationDepthLocked(conn, clamped);
         return true;
      }

      void ModuleCanvas::applyModulationDepthLocked(Connection& conn, float depth)
      {
         const float clamped = std::clamp(depth, -1.0f, 1.0f);
         if (clamped == conn.modDepth)
            return;
         conn.modDepth = clamped;
         if (!sendModulationDepthLocked(conn))
            publishAudioGraphSnapshotLocked();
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
         UndoCommand command = UndoCommand::modulation(cableOf(conn));
         command.afterBipolar = bipolar;
         recordLocked(std::move(command));
         conn.modBipolar = bipolar;
         publishAudioGraphSnapshotLocked();
         return true;
      }

      bool ModuleCanvas::setModulationCurve(int sourceId, int sourcePort, int destId, const std::string& control, ModCurve curve)
      {
         Lock lock(mMutex);
         const int index = findModulationLocked(sourceId, sourcePort, destId, control);
         if (index < 0 || static_cast<int>(curve) < 0 || static_cast<int>(curve) >= kModCurveCount)
            return false;
         Connection& conn = mConnections[static_cast<size_t>(index)];
         if (conn.modCurve == curve)
            return true;
         UndoCommand command = UndoCommand::modulation(cableOf(conn));
         command.afterCurve = curve;
         recordLocked(std::move(command));
         conn.modCurve = curve;
         publishAudioGraphSnapshotLocked();
         return true;
      }

      std::vector<ModuleCanvas::ModulationInfo> ModuleCanvas::modulationsOf(int moduleId, const std::string& control) const
      {
         ReadLock lock(mMutex);
         std::vector<ModulationInfo> result;
         const auto module = mModules.find(moduleId);
         if (module == mModules.end())
            return result;
         const int port = controlPortOf(*module->second, control);
         for (const Connection& conn : mConnections)
         {
            if (port >= 0 && conn.destModuleId == moduleId && conn.destPortIndex == port)
               result.push_back({ conn.sourceModuleId, conn.sourcePortIndex, conn.modDepth, conn.modBipolar, conn.modCurve });
         }
         return result;
      }


      // --- Canvas gestures --------------------------------------------------------------------

      bool ModuleCanvas::findDropTargetLocked(float worldX, float worldY, int& destId, int& destPort, std::string& control) const
      {
         control.clear();
         if (findPortAt(worldX, worldY, false, destId, destPort))
            return true;
         // Modulation and Audio outputs also land on the control under the pointer.
         const auto source = mModules.find(mConnectSourceId);
         if (source == mModules.end())
            return false;
         const PortType sourceType = outputTypeOf(*source->second, mConnectSourcePort);
         if (sourceType != PortType::Modulation && sourceType != PortType::Audio)
            return false;
         const int id = moduleAtWorldLocked(worldX, worldY);
         if (id < 0)
            return false;
         const Module& module = *mModules.at(id);
         if (module.isMinimized() || module.hitTitleBar(worldX, worldY))
            return false;
         const std::string name = module.controlNameAt(worldX, worldY);
         const int port = name.empty() ? -1 : controlPortOf(module, name);
         if (port < 0)
            return false;
         destId = id;
         destPort = port;
         control = name;
         return true;
      }

      bool ModuleCanvas::beginModDepthGestureLocked(int moduleId, float worldX, float worldY)
      {
         const auto it = mModules.find(moduleId);
         if (it == mModules.end())
            return false;
         const Module& module = *it->second;
         if (module.isMinimized() || module.hitTitleBar(worldX, worldY))
            return false;
         const std::string name = module.controlNameAt(worldX, worldY);
         const int port = name.empty() ? -1 : controlPortOf(module, name);
         if (port < 0)
            return false;
         // The newest cable onto the control: the one most likely just added.
         for (auto conn = mConnections.rbegin(); conn != mConnections.rend(); ++conn)
         {
            if (conn->destModuleId != moduleId || conn->destPortIndex != port)
               continue;
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            mModDepthWidth = module.controlRect(name, x, y, w, h) && w > 1.0f ? w : std::max(1.0f, module.getWidth());
            mModDepthModuleId = moduleId;
            mModDepthControl = name;
            mModDepthCable = cableOf(*conn);
            mModDepthStart = conn->modDepth;
            mModDepthStartWorldX = worldX;
            return true;
         }
         return false;
      }

      void ModuleCanvas::updateModDepthGestureLocked(float worldX)
      {
         const UndoConnection& cable = mModDepthCable;
         const int index =
         findModulationLocked(cable.sourceModuleId, cable.sourcePortIndex, cable.destModuleId, mModDepthControl);
         if (index < 0)
            return;
         // Dragging across the whole control is a depth of 1 (the full range, log controls included).
         const float depth = mModDepthStart + (worldX - mModDepthStartWorldX) / mModDepthWidth;
         applyModulationDepthLocked(mConnections[static_cast<size_t>(index)], depth);
      }

      void ModuleCanvas::endModDepthGestureLocked()
      {
         if (mModDepthModuleId < 0)
            return;
         const UndoConnection& cable = mModDepthCable;
         const int index =
         findModulationLocked(cable.sourceModuleId, cable.sourcePortIndex, cable.destModuleId, mModDepthControl);
         if (index >= 0)
         {
            const Connection& conn = mConnections[static_cast<size_t>(index)];
            if (conn.modDepth != mModDepthStart)
            {
               UndoCommand command = UndoCommand::modulation(cableOf(conn));
               command.before = mModDepthStart;
               recordLocked(std::move(command));
            }
         }
         mModDepthModuleId = -1;
         mModDepthControl.clear();
      }

      void ModuleCanvas::setControlModulationBipolarLocked(int moduleId, const std::string& control, bool bipolar)
      {
         const auto it = mModules.find(moduleId);
         const int port = it == mModules.end() ? -1 : controlPortOf(*it->second, control);
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         for (Connection& conn : mConnections)
         {
            if (port < 0 || conn.destModuleId != moduleId || conn.destPortIndex != port || conn.modBipolar == bipolar)
               continue;
            UndoCommand command = UndoCommand::modulation(cableOf(conn));
            command.afterBipolar = bipolar;
            group.children.push_back(std::move(command));
            conn.modBipolar = bipolar;
         }
         if (group.children.empty())
            return;
         if (group.children.size() == 1)
            recordLocked(std::move(group.children.front()));
         else
            recordLocked(std::move(group));
         publishAudioGraphSnapshotLocked();
      }

      void ModuleCanvas::cycleControlModulationCurveLocked(int moduleId, const std::string& control)
      {
         const auto mods = modulationsOf(moduleId, control);
         if (mods.empty())
            return;
         // One curve for every cable onto the control, stepping on from the newest one's.
         const auto next = static_cast<ModCurve>((static_cast<int>(mods.back().curve) + 1) % kModCurveCount);
         const int port = controlPortOf(*mModules.at(moduleId), control);
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         for (Connection& conn : mConnections)
         {
            if (conn.destModuleId != moduleId || conn.destPortIndex != port || conn.modCurve == next)
               continue;
            UndoCommand command = UndoCommand::modulation(cableOf(conn));
            command.afterCurve = next;
            group.children.push_back(std::move(command));
            conn.modCurve = next;
         }
         recordLocked(std::move(group));
         publishAudioGraphSnapshotLocked();
      }

      void ModuleCanvas::removeControlModulationLocked(int moduleId, const std::string& control)
      {
         const auto it = mModules.find(moduleId);
         const int port = it == mModules.end() ? -1 : controlPortOf(*it->second, control);
         UndoCommand group;
         group.kind = UndoCommand::Kind::Group;
         for (const Connection& conn : mConnections)
         {
            if (port >= 0 && conn.destModuleId == moduleId && conn.destPortIndex == port)
               group.children.push_back(UndoCommand::cable(UndoCommand::Kind::Disconnect, cableOf(conn)));
         }
         if (group.children.empty())
            return;
         mConnections.erase(std::remove_if(mConnections.begin(), mConnections.end(),
                                           [&](const Connection& conn)
                                           {
                                              return conn.destModuleId == moduleId && conn.destPortIndex == port;
                                           }),
                            mConnections.end());
         if (group.children.size() == 1)
            recordLocked(std::move(group.children.front()));
         else
            recordLocked(std::move(group));
         publishAudioGraphSnapshotLocked();
      }

      // --- Drawing ---------------------------------------------------------------------------

      void ModuleCanvas::renderModulationOverlay(Renderer2D& renderer, const Module& module)
      {
         if (module.isMinimized())
            return;
         const int moduleId = module.getId();
         const auto toScreenX = [this](float worldX)
         {
            return worldToScreenX(worldX);
         };
         const auto toScreenY = [this](float worldY)
         {
            return worldToScreenY(worldY);
         };

         // The control a dragged cable would land on.
         if (mIsConnecting && mConnectTargetModuleId == moduleId && !mConnectTargetControl.empty())
         {
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            if (module.controlRect(mConnectTargetControl, x, y, w, h))
            {
               renderer.strokeColor(mConnectTargetCompatible ? UITheme::kAccentMagenta : Color(0.95f, 0.2f, 0.2f, 0.9f));
               renderer.strokeWidth(1.5f);
               renderer.roundedRect(toScreenX(x) - 2.0f, toScreenY(y) - 2.0f, w * mScale + 4.0f, h * mScale + 4.0f, 3.0f);
               renderer.stroke();
            }
         }

         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(module.getType());
         if (!adapter)
            return;
         const ParamTable table = adapter->paramTable();
         // Each modulated control once: the range its cables sweep, as a bar under the slider.
         uint64_t drawnLow = 0; // ids < 64 (every current table); larger ids are drawn each time
         for (size_t i = 0; i < mConnections.size(); ++i)
         {
            const Connection& first = mConnections[i];
            if (first.destModuleId != moduleId || !isParamPort(first.destPortIndex))
               continue;
            const ParamId id = paramIdOfPort(first.destPortIndex);
            if (id >= table.size())
               continue;
            if (id < 64)
            {
               if ((drawnLow & (uint64_t{ 1 } << id)) != 0)
                  continue;
               drawnLow |= uint64_t{ 1 } << id;
            }
            const ParamDescriptor& param = table[id];
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            if (!module.controlRect(param.name, x, y, w, h))
               continue;
            float low = 0.0f;
            float high = 0.0f;
            for (size_t j = i; j < mConnections.size(); ++j)
            {
               const Connection& conn = mConnections[j];
               if (conn.destModuleId != moduleId || conn.destPortIndex != first.destPortIndex)
                  continue;
               // A bipolar cable swings both ways; a unipolar one only toward its depth's sign.
               const float d = conn.modDepth;
               low += conn.modBipolar ? -std::fabs(d) : std::min(0.0f, d);
               high += conn.modBipolar ? std::fabs(d) : std::max(0.0f, d);
            }
            const float base = module.getControlValue(param.name);
            // Where the widget itself shows a value, so a mark lines up with the thumb.
            const auto positionOf = [&](float value)
            {
               const float shown = module.controlPosition(param.name, value);
               return shown >= 0.0f ? shown : sliderPosition(param, value);
            };
            const float t0 = positionOf(modulateParamValue(param, base, low));
            const float t1 = positionOf(modulateParamValue(param, base, high));
            const float tb = positionOf(base);
            float amount = 0.0f;
            const bool hasLive = liveModulationAmountLocked(moduleId, first.destPortIndex, amount);
            const float tl = hasLive ? positionOf(modulateParamValue(param, base, amount)) : tb;
            Color accent = first.color;
            accent.a = 0.9f;

            float knobX = 0.0f, knobY = 0.0f, knobR = 0.0f;
            if (module.controlKnob(param.name, knobX, knobY, knobR))
            {
               // A knob: the swept range as a ring in the cable's colour, the live value as a dot on
               // it. The knob's own pointer is the set value.
               constexpr float kStart = 0.75f * 3.14159265f;
               constexpr float kSweep = 1.5f * 3.14159265f;
               const float cx = toScreenX(knobX);
               const float cy = toScreenY(knobY);
               const float ringR = (knobR + Module::kKnobRingGap) * mScale;
               const int pieces = std::max(1, static_cast<int>(std::ceil((t1 - t0) * 24.0f)));
               renderer.strokeColor(accent);
               renderer.strokeWidth(std::max(1.5f, 2.5f * mScale));
               for (int piece = 0; piece < pieces; ++piece)
               {
                  const float a0 = kStart + kSweep * (t0 + (t1 - t0) * static_cast<float>(piece) / static_cast<float>(pieces));
                  const float a1 = kStart + kSweep * (t0 + (t1 - t0) * static_cast<float>(piece + 1) / static_cast<float>(pieces));
                  renderer.line(cx + std::cos(a0) * ringR, cy + std::sin(a0) * ringR, cx + std::cos(a1) * ringR,
                                cy + std::sin(a1) * ringR);
               }
               if (hasLive)
               {
                  const float angle = kStart + kSweep * tl;
                  renderer.fillColor(mixLive(first.color));
                  renderer.circle(cx + std::cos(angle) * ringR, cy + std::sin(angle) * ringR, std::max(2.0f, 2.6f * mScale));
                  renderer.fill();
               }
               continue;
            }

            // A bar: the swept range in the cable's colour under the track, the set value in white, the
            // live value on the track. None of it covers the control's name or value.
            float tx = x, ty = y, tw = w, th = h;
            module.controlTrack(param.name, tx, ty, tw, th);
            const float barH = std::max(2.0f, 3.0f * mScale);
            const float sx = toScreenX(tx);
            const float sw = tw * mScale;
            // Under the track when the control's rect has room there, else along its bottom edge.
            const bool under = ty + th + 3.0f <= y + h + 0.01f;
            const float sy = under ? toScreenY(ty + th) : toScreenY(y + h) - barH;
            const float liveTop = toScreenY(ty);
            const float liveHeight = (under ? sy + barH : toScreenY(ty + th)) - liveTop;
            renderer.fillColor(accent);
            renderer.rect(sx + sw * t0, sy, std::max(1.5f, sw * (t1 - t0)), barH);
            renderer.fill();
            renderer.fillColor(Color(1.0f, 1.0f, 1.0f, 0.9f));
            renderer.rect(sx + sw * tb - 0.75f, sy - barH * 0.5f, 1.5f, barH * 1.5f);
            renderer.fill();
            if (hasLive)
            {
               const float markW = std::max(2.5f, 3.0f * mScale);
               const float lx = std::clamp(sx + sw * tl - markW * 0.5f, sx, sx + sw - markW);
               renderer.fillColor(Color(0.0f, 0.0f, 0.0f, 0.55f));
               renderer.rect(lx - 1.0f, liveTop - 1.0f, markW + 2.0f, liveHeight + 2.0f);
               renderer.fill();
               renderer.fillColor(mixLive(first.color));
               renderer.rect(lx, liveTop, markW, liveHeight);
               renderer.fill();
            }
         }

         // The depth being dragged, next to the control.
         if (mModDepthModuleId == moduleId && !mModDepthControl.empty())
         {
            const UndoConnection& cable = mModDepthCable;
            const int index =
            findModulationLocked(cable.sourceModuleId, cable.sourcePortIndex, cable.destModuleId, mModDepthControl);
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            if (index >= 0 && module.controlRect(mModDepthControl, x, y, w, h))
            {
               const Connection& conn = mConnections[static_cast<size_t>(index)];
               char text[48];
               snprintf(text, sizeof(text), "mod %+.0f%% %s", conn.modDepth * 100.0f, conn.modBipolar ? "bi" : "uni");
               const float font = 10.0f;
               // Beside the module, so it covers no other control.
               drawText(renderer, toScreenX(module.getX() + module.getWidth()) + 6.0f,
                        textBaselineCentered(toScreenY(y + h * 0.5f), font), text, UITheme::kAccentMagenta, font);
            }
         }
      }

   } // namespace wasm
} // namespace bespoke
