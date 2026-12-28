/**
 * BespokeSynth WASM - Audio process plan compiler
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/AudioProcessPlan.h"
#include "BespokeWasm/AudioGraphTypes.h"
#include "BespokeWasm/WasmModuleAdapter.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         std::atomic<uint64_t> gPlanCompileCount{ 0 };

         /** Range over the entries appended to `list` since `begin`. */
         template <typename T>
         PlanRange rangeSince(const std::vector<T>& list, size_t begin)
         {
            return { static_cast<uint32_t>(begin), static_cast<uint32_t>(list.size() - begin) };
         }

         PlanChannelMix channelMixFor(const WasmModuleAdapter* adapter, int destPort)
         {
            if (!adapter)
               return PlanChannelMix::AsIs;
            const auto inputs = adapter->inputPorts();
            if (destPort < 0 || destPort >= static_cast<int>(inputs.size()))
               return PlanChannelMix::AsIs;
            switch (inputs[static_cast<size_t>(destPort)].channels)
            {
               case PortChannels::Mono:
                  return PlanChannelMix::ToMono;
               case PortChannels::Stereo:
                  return PlanChannelMix::ToStereo;
               default:
                  return PlanChannelMix::AsIs;
            }
         }

         bool participatesInAudioTopology(const WasmModuleAdapter* adapter)
         {
            if (!adapter)
               return false;
            switch (adapter->audioRole())
            {
               case WasmAudioRole::AudioSource:
               case WasmAudioRole::AudioProcessor:
               case WasmAudioRole::Sink:
                  return true;
               default:
                  return false;
            }
         }

         /** Ordinal of output `portIndex` among the adapter's Audio outputs (0 for a legacy/unknown port). */
         int audioOutputOrdinal(const WasmModuleAdapter* adapter, int portIndex)
         {
            if (!adapter)
               return 0;
            const auto outputs = adapter->outputPorts();
            int ordinal = 0;
            for (int i = 0; i < static_cast<int>(outputs.size()); ++i)
            {
               if (outputs[static_cast<size_t>(i)].type != PortType::Audio)
                  continue;
               if (i == portIndex)
                  return ordinal;
               ++ordinal;
            }
            return 0;
         }

         /** Ordinal of output `portIndex` among the adapter's Modulation outputs (0 for an unknown port). */
         int modulationOutputOrdinal(const WasmModuleAdapter* adapter, int portIndex)
         {
            if (!adapter)
               return 0;
            const auto outputs = adapter->outputPorts();
            if (portIndex < 0 || portIndex >= static_cast<int>(outputs.size()) ||
                outputs[static_cast<size_t>(portIndex)].type != PortType::Modulation)
               return 0;
            return static_cast<int>(std::count_if(outputs.begin(), outputs.begin() + portIndex, [](const PortDescriptor& port)
                                                  {
                                                     return port.type == PortType::Modulation;
                                                  }));
         }

         int modulationOutputCount(const WasmModuleAdapter* adapter)
         {
            if (!adapter)
               return 1;
            int count = 0;
            for (const PortDescriptor& port : adapter->outputPorts())
               count += port.type == PortType::Modulation ? 1 : 0;
            return std::clamp(count, 1, 1 + kMaxAuxModulationOutputs);
         }

         /** The ordinal, among the source's outputs of its type, of the control signal `conn` carries. */
         int signalOutputOrdinal(const WasmModuleAdapter* adapter, const AudioGraphConnection& conn)
         {
            return conn.sourcePortType == PortType::Audio ? audioOutputOrdinal(adapter, conn.sourcePortIndex)
                                                          : modulationOutputOrdinal(adapter, conn.sourcePortIndex);
         }

         int audioOutputCount(const WasmModuleAdapter* adapter)
         {
            if (!adapter)
               return 1;
            int count = 0;
            for (const PortDescriptor& port : adapter->outputPorts())
               count += port.type == PortType::Audio ? 1 : 0;
            return std::max(1, count);
         }

         /** One audio output of one module (the key of its buffer slot). */
         int64_t audioOutputKey(int moduleId, int ordinal)
         {
            return (static_cast<int64_t>(moduleId) << 8) | static_cast<int64_t>(ordinal & 0xff);
         }

         /** -1 when the source has at most one Note output (no filtering), else the Note ordinal. */
         int noteOutputOrdinal(const WasmModuleAdapter* adapter, int sourcePortIndex)
         {
            if (!adapter)
               return -1;
            int noteOutputs = 0;
            int ordinal = -1;
            const auto outputs = adapter->outputPorts();
            for (int i = 0; i < static_cast<int>(outputs.size()); ++i)
            {
               if (outputs[static_cast<size_t>(i)].type != PortType::Note)
                  continue;
               if (i == sourcePortIndex)
                  ordinal = noteOutputs;
               ++noteOutputs;
            }
            if (ordinal == 0 && adapter->firstNoteOutputCarriesAll())
               return -1;
            return noteOutputs > 1 ? ordinal : -1;
         }

         /**
          * Order event emitters so processors (clockdivider for pulses; chorder, arp, filter,
          * router for notes) run after the emitters feeding them. Nodes caught in a cycle keep
          * their original relative order; the edge that closes the cycle is ignored by the engine
          * (it only reads earlier scratch slots).
          */
         std::vector<int> orderEventSources(const AudioGraphSnapshot& snapshot,
                                            const std::vector<int>& nodeIndices,
                                            const std::unordered_map<int, std::vector<std::pair<int, int>>>& inputsByDest)
         {
            std::unordered_map<int, int> positionByModuleId;
            for (int i = 0; i < static_cast<int>(nodeIndices.size()); ++i)
               positionByModuleId[snapshot.nodes[static_cast<size_t>(nodeIndices[static_cast<size_t>(i)])].id] = i;

            std::vector<int> indegree(nodeIndices.size(), 0);
            std::vector<std::vector<int>> children(nodeIndices.size());
            for (int i = 0; i < static_cast<int>(nodeIndices.size()); ++i)
            {
               const int moduleId = snapshot.nodes[static_cast<size_t>(nodeIndices[static_cast<size_t>(i)])].id;
               auto inputs = inputsByDest.find(moduleId);
               if (inputs == inputsByDest.end())
                  continue;
               for (const auto& [sourceId, sourcePort] : inputs->second)
               {
                  (void)sourcePort;
                  auto src = positionByModuleId.find(sourceId);
                  if (src == positionByModuleId.end() || src->second == i)
                     continue;
                  children[static_cast<size_t>(src->second)].push_back(i);
                  ++indegree[static_cast<size_t>(i)];
               }
            }

            std::vector<int> ordered;
            std::vector<bool> placed(nodeIndices.size(), false);
            ordered.reserve(nodeIndices.size());
            bool progress = true;
            while (progress)
            {
               progress = false;
               for (int i = 0; i < static_cast<int>(nodeIndices.size()); ++i)
               {
                  if (placed[static_cast<size_t>(i)] || indegree[static_cast<size_t>(i)] != 0)
                     continue;
                  placed[static_cast<size_t>(i)] = true;
                  ordered.push_back(nodeIndices[static_cast<size_t>(i)]);
                  for (int child : children[static_cast<size_t>(i)])
                     --indegree[static_cast<size_t>(child)];
                  progress = true;
               }
            }
            for (int i = 0; i < static_cast<int>(nodeIndices.size()); ++i)
            {
               if (!placed[static_cast<size_t>(i)])
                  ordered.push_back(nodeIndices[static_cast<size_t>(i)]);
            }
            return ordered;
         }

         using ModuleEdges = std::unordered_map<int, std::vector<int>>;
         using PortEdges = std::unordered_map<int, std::vector<std::pair<int, int>>>;

         /**
          * Names the note cables into `moduleId` that something plays into, whatever their order; 0
          * without a cable. A bypassed source counts as unplugged: its note-offs will not come.
          */
         uint32_t noteSourceKeyOf(const PortEdges& noteInputsByDest,
                                  const std::unordered_map<int, int>& noteScratchByModuleId,
                                  int moduleId)
         {
            const auto inputs = noteInputsByDest.find(moduleId);
            if (inputs == noteInputsByDest.end())
               return 0;
            uint32_t key = 0;
            for (const auto& [sourceId, sourcePort] : inputs->second)
            {
               if (noteScratchByModuleId.count(sourceId) == 0)
                  continue;
               uint32_t hash = (static_cast<uint32_t>(sourceId) * 31u + static_cast<uint32_t>(sourcePort) + 1u) * 2654435761u;
               hash ^= hash >> 15;
               key += hash * 2246822519u;
            }
            return key != 0 ? key : 1u;
         }

         /**
          * The note emitters `moduleId` hears, through any note effects; -1 is the performance.
          * `noteEffectIds` are the modules that play what they hear (a chorder, an arpeggiator).
          */
         std::unordered_set<int> noteOriginsOf(const PortEdges& noteInputsByDest,
                                               const std::unordered_set<int>& noteEffectIds,
                                               int moduleId)
         {
            std::unordered_set<int> origins;
            std::vector<int> pending{ moduleId };
            while (!pending.empty())
            {
               const int id = pending.back();
               pending.pop_back();
               // A sequencer plays its own notes, whatever it records from its input.
               if (id != moduleId && noteEffectIds.count(id) == 0)
                  continue;
               const auto inputs = noteInputsByDest.find(id);
               if (inputs == noteInputsByDest.end())
               {
                  origins.insert(-1);
                  continue;
               }
               for (const auto& [sourceId, sourcePort] : inputs->second)
               {
                  (void)sourcePort;
                  if (origins.insert(sourceId).second)
                     pending.push_back(sourceId);
               }
            }
            return origins;
         }

         /**
          * PlanStep::releaseEnvelopes. A note-driven source has to outlast its key while an adsr
          * further down fades it. The walk from the source stops at each such envelope that plays the
          * same notes. A source that also reaches the Output around them gets none: there its voices
          * would ring at full level instead of fading.
          */
         void planReleaseEnvelopes(const AudioGraphSnapshot& snapshot,
                                   AudioProcessPlan& plan,
                                   const ModuleEdges& audioChildren,
                                   const ModuleEdges& allChildren,
                                   const PortEdges& noteInputsByDest)
         {
            auto& registry = WasmModuleAdapterRegistry::instance();
            std::unordered_map<int, const PlanStep*> stepById;
            std::vector<int> envelopeSteps; // module ids
            for (const PlanStep& step : plan.steps)
            {
               stepById[step.moduleId] = &step;
               const WasmModuleAdapter* adapter = registry.adapterAt(step.typeIndex);
               const void* params = snapshot.paramsFor(snapshot.nodes[static_cast<size_t>(step.nodeIndex)]);
               if (adapter && params && step.kind == PlanStepKind::Audio && adapter->voiceReleaseMs(params) > 0.0f)
                  envelopeSteps.push_back(step.moduleId);
            }
            if (envelopeSteps.empty())
               return;
            std::unordered_set<int> noteEffectIds;
            for (int nodeIndex : plan.noteSourceNodeIndices)
            {
               const auto& node = snapshot.nodes[static_cast<size_t>(nodeIndex)];
               const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
               if (adapter && adapter->audioRole() == WasmAudioRole::NoteProcessor && adapter->category() != ModuleCategory::Pulse)
                  noteEffectIds.insert(node.id);
            }
            std::unordered_map<int, std::unordered_set<int>> envelopeOrigins; // envelope module id -> notes it hears
            for (int moduleId : envelopeSteps)
               envelopeOrigins[moduleId] = noteOriginsOf(noteInputsByDest, noteEffectIds, moduleId);

            for (PlanStep& step : plan.steps)
            {
               const WasmModuleAdapter* adapter = registry.adapterAt(step.typeIndex);
               if (!adapter || step.audioRole != WasmAudioRole::AudioSource)
                  continue;
               const auto inputs = adapter->inputPorts();
               if (std::none_of(inputs.begin(), inputs.end(), [](const PortDescriptor& port)
                                {
                                   return port.type == PortType::Note;
                                }))
                  continue;

               const std::unordered_set<int> origins = noteOriginsOf(noteInputsByDest, noteEffectIds, step.moduleId);
               std::vector<int> envelopes;
               // True when the walk reaches the Output without passing one of the source's envelopes.
               auto walk = [&](const ModuleEdges& children)
               {
                  std::unordered_set<int> seen{ step.moduleId };
                  std::vector<int> pending{ step.moduleId };
                  bool bare = false;
                  while (!pending.empty())
                  {
                     const auto edges = children.find(pending.back());
                     pending.pop_back();
                     if (edges == children.end())
                        continue;
                     for (int child : edges->second)
                     {
                        const auto placed = stepById.find(child);
                        if (placed == stepById.end() || !seen.insert(child).second)
                           continue;
                        const auto envelope = envelopeOrigins.find(child);
                        if (envelope != envelopeOrigins.end() &&
                            std::any_of(origins.begin(), origins.end(), [&envelope](int origin)
                                        {
                                           return envelope->second.count(origin) != 0;
                                        }))
                        {
                           const int nodeIndex = placed->second->nodeIndex;
                           if (std::find(envelopes.begin(), envelopes.end(), nodeIndex) == envelopes.end())
                              envelopes.push_back(nodeIndex);
                           continue;
                        }
                        bare = bare || placed->second->audioRole == WasmAudioRole::Sink;
                        pending.push_back(child);
                     }
                  }
                  return bare;
               };
               if (walk(audioChildren))
                  continue;
               // Cables onto controls too: an oscillator bending another one rings as long as that one.
               walk(allChildren);
               std::sort(envelopes.begin(), envelopes.end());
               const size_t begin = plan.releaseEnvelopeNodes.size();
               plan.releaseEnvelopeNodes.insert(plan.releaseEnvelopeNodes.end(), envelopes.begin(), envelopes.end());
               step.releaseEnvelopes = rangeSince(plan.releaseEnvelopeNodes, begin);
            }
         }
      }

      uint64_t audioPlanCompileCount()
      {
         return gPlanCompileCount.load(std::memory_order_relaxed);
      }

      void compileAudioProcessPlan(const AudioGraphSnapshot& snapshot, AudioProcessPlan& plan)
      {
         gPlanCompileCount.fetch_add(1, std::memory_order_relaxed);
         plan = AudioProcessPlan{};
         if (snapshot.nodes.empty())
            return;

         auto& registry = WasmModuleAdapterRegistry::instance();

         int maxModuleId = -1;
         for (const auto& node : snapshot.nodes)
            maxModuleId = std::max(maxModuleId, node.id);

         plan.nodeIndexByModuleId.assign(static_cast<size_t>(maxModuleId + 1), -1);
         for (size_t i = 0; i < snapshot.nodes.size(); ++i)
         {
            const int id = snapshot.nodes[i].id;
            if (id >= 0 && id < static_cast<int>(plan.nodeIndexByModuleId.size()))
               plan.nodeIndexByModuleId[static_cast<size_t>(id)] = static_cast<int>(i);
         }
         auto nodeOf = [&plan](int moduleId)
         {
            return moduleId >= 0 && moduleId < static_cast<int>(plan.nodeIndexByModuleId.size())
                   ? plan.nodeIndexByModuleId[static_cast<size_t>(moduleId)]
                   : -1;
         };
         auto adapterOf = [&](int moduleId) -> const WasmModuleAdapter*
         {
            const int nodeIndex = nodeOf(moduleId);
            return nodeIndex >= 0 ? registry.adapterAt(snapshot.nodes[static_cast<size_t>(nodeIndex)].typeIndex) : nullptr;
         };

         /** One output of a step, as a consumer names it. */
         struct SignalEdge
         {
            int sourceId = -1;
            int sourceOutput = 0; // ordinal among the source's outputs of the cable's type
            int destPort = 0;
            int feedbackLine = -1; // >= 0: the cable closes a loop and reads plan.feedbackLines[line].delayed
         };
         // (source module id, port) pairs: source output port for note/pulse.
         std::unordered_map<int, std::vector<SignalEdge>> audioInputsByDest;
         std::unordered_map<int64_t, int> cablesByAudioOutput;
         std::unordered_map<int, std::vector<SignalEdge>> modulationInputsByDest;
         std::unordered_map<int, std::vector<std::pair<int, int>>> noteInputsByDest;
         std::unordered_map<int, std::vector<std::pair<int, int>>> pulseInputsByDest;
         std::unordered_map<int, std::vector<int>> stepChildrenBySource;
         std::unordered_map<int, std::vector<int>> noteDestsBySource;
         std::unordered_map<int, int> indegree;
         std::unordered_set<int> audioModuleIds; // audio steps
         std::unordered_set<int> modulationModuleIds; // modulation steps
         std::vector<int> stepModuleIds; // node order

         for (size_t nodeIndex = 0; nodeIndex < snapshot.nodes.size(); ++nodeIndex)
         {
            const auto& node = snapshot.nodes[nodeIndex];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (!node.enabled || !adapter)
               continue;

            if (participatesInAudioTopology(adapter))
               audioModuleIds.insert(node.id);
            if (adapter->audioRole() == WasmAudioRole::ModulationSource)
               modulationModuleIds.insert(node.id);
            if (audioModuleIds.count(node.id) || modulationModuleIds.count(node.id))
            {
               indegree[node.id] = 0;
               stepModuleIds.push_back(node.id);
            }

            if (adapter->audioRole() == WasmAudioRole::NoteSource ||
                adapter->audioRole() == WasmAudioRole::NoteProcessor)
               plan.noteSourceNodeIndices.push_back(static_cast<int>(nodeIndex));
            if (adapter->audioRole() == WasmAudioRole::PulseSource)
               plan.pulseSourceNodeIndices.push_back(static_cast<int>(nodeIndex));
         }
         auto isStep = [&](int moduleId)
         {
            return audioModuleIds.count(moduleId) != 0 || modulationModuleIds.count(moduleId) != 0;
         };
         // A control signal comes from a modulation step's Mod output or an audio step's Audio output.
         auto isSignalSource = [&](const AudioGraphConnection& conn)
         {
            return (conn.sourcePortType == PortType::Modulation && modulationModuleIds.count(conn.sourceModuleId)) ||
                   (conn.sourcePortType == PortType::Audio && audioModuleIds.count(conn.sourceModuleId));
         };
         // Whether `to` is `from` or downstream of it over the step edges taken so far.
         std::vector<int> reachStack;
         std::unordered_set<int> reachSeen;
         auto reaches = [&](int from, int to)
         {
            if (from == to)
               return true;
            reachStack.assign(1, from);
            reachSeen.clear();
            reachSeen.insert(from);
            while (!reachStack.empty())
            {
               const int id = reachStack.back();
               reachStack.pop_back();
               const auto children = stepChildrenBySource.find(id);
               if (children == stepChildrenBySource.end())
                  continue;
               for (int child : children->second)
               {
                  if (child == to)
                     return true;
                  if (reachSeen.insert(child).second)
                     reachStack.push_back(child);
               }
            }
            return false;
         };
         // False when the edge would close a loop: the caller makes the cable a feedback line instead.
         auto addStepEdge = [&](int sourceId, int destId)
         {
            if (reaches(destId, sourceId))
               return false;
            stepChildrenBySource[sourceId].push_back(destId);
            ++indegree[destId];
            return true;
         };
         struct FeedbackSource
         {
            int sourceOutput = 0;
            bool fromAudio = false;
         };
         std::vector<FeedbackSource> feedbackSources; // parallel to plan.feedbackLines
         auto addFeedbackLine = [&](const AudioGraphConnection& conn, int sourceOutput)
         {
            PlanFeedbackLine line;
            line.sourceModuleId = conn.sourceModuleId;
            line.sourcePortIndex = conn.sourcePortIndex;
            line.destModuleId = conn.destModuleId;
            line.destPortIndex = conn.destPortIndex;
            plan.feedbackLines.push_back(line);
            feedbackSources.push_back({ sourceOutput, conn.sourcePortType == PortType::Audio });
            return static_cast<int>(plan.feedbackLines.size()) - 1;
         };
         // A cable onto an audio control of an enabled module, from a control signal.
         auto paramRouteUsable = [&](const AudioGraphConnection& conn)
         {
            const int destNode = nodeOf(conn.destModuleId);
            if (destNode < 0 || !snapshot.nodes[static_cast<size_t>(destNode)].enabled ||
                conn.sourceModuleId == conn.destModuleId || !isSignalSource(conn))
               return false;
            const WasmModuleAdapter* destAdapter = registry.adapterAt(snapshot.nodes[static_cast<size_t>(destNode)].typeIndex);
            const ParamTable table = destAdapter ? destAdapter->paramTable() : ParamTable{};
            const ParamId paramId = paramIdOfPort(conn.destPortIndex);
            return paramId < table.size() && table[paramId].isModulatable();
         };

         // Param routes, created in their final order (by destination node, then connection order).
         struct RouteSource
         {
            int sourceId = -1;
            int sourceOutput = 0;
            bool fromAudio = false;
            int feedbackLine = -1;
         };
         std::vector<std::vector<int>> paramConnectionsByNode(snapshot.nodes.size());
         std::unordered_map<int, int> feedbackLineByConnection; // param-port cables that close a loop

         for (size_t connIndex = 0; connIndex < snapshot.connections.size(); ++connIndex)
         {
            const auto& conn = snapshot.connections[connIndex];
            if (isParamPort(conn.destPortIndex))
            {
               const int destNode = nodeOf(conn.destModuleId);
               if (destNode >= 0)
                  paramConnectionsByNode[static_cast<size_t>(destNode)].push_back(static_cast<int>(connIndex));
               if (paramRouteUsable(conn) && isStep(conn.destModuleId))
               {
                  const int sourceOutput = signalOutputOrdinal(adapterOf(conn.sourceModuleId), conn);
                  if (!addStepEdge(conn.sourceModuleId, conn.destModuleId))
                     feedbackLineByConnection[static_cast<int>(connIndex)] = addFeedbackLine(conn, sourceOutput);
                  else if (conn.sourcePortType == PortType::Audio)
                     ++cablesByAudioOutput[audioOutputKey(conn.sourceModuleId, sourceOutput)];
               }
            }
            else if (conn.sourcePortType == PortType::Audio && conn.destPortType == PortType::Audio &&
                     audioModuleIds.count(conn.sourceModuleId) && audioModuleIds.count(conn.destModuleId))
            {
               const int sourceOutput = audioOutputOrdinal(adapterOf(conn.sourceModuleId), conn.sourcePortIndex);
               int line = -1;
               if (!addStepEdge(conn.sourceModuleId, conn.destModuleId))
                  line = addFeedbackLine(conn, sourceOutput);
               else
                  ++cablesByAudioOutput[audioOutputKey(conn.sourceModuleId, sourceOutput)];
               audioInputsByDest[conn.destModuleId].push_back({ conn.sourceModuleId, sourceOutput, conn.destPortIndex, line });
            }
            else if (conn.destPortType == PortType::Modulation && isSignalSource(conn) && isStep(conn.destModuleId) &&
                     conn.sourceModuleId != conn.destModuleId)
            {
               // A Mod output, or an Audio output used as a control signal, into a Modulation port.
               const int sourceOutput = signalOutputOrdinal(adapterOf(conn.sourceModuleId), conn);
               int line = -1;
               if (!addStepEdge(conn.sourceModuleId, conn.destModuleId))
                  line = addFeedbackLine(conn, sourceOutput);
               else if (conn.sourcePortType == PortType::Audio)
                  ++cablesByAudioOutput[audioOutputKey(conn.sourceModuleId, sourceOutput)];
               modulationInputsByDest[conn.destModuleId].push_back(
               { conn.sourceModuleId, sourceOutput, conn.destPortIndex, line });
            }
            else if (conn.sourcePortType == PortType::Note && conn.destPortType == PortType::Note)
            {
               noteInputsByDest[conn.destModuleId].push_back({ conn.sourceModuleId, conn.sourcePortIndex });
               noteDestsBySource[conn.sourceModuleId].push_back(conn.destModuleId);
            }
            else if (conn.sourcePortType == PortType::Pulse && conn.destPortType == PortType::Pulse)
            {
               pulseInputsByDest[conn.destModuleId].push_back({ conn.sourceModuleId, conn.sourcePortIndex });
            }
         }

         std::vector<RouteSource> routeSources;
         std::unordered_map<int, std::vector<int>> heldRoutesBySource; // source module id -> route indices
         plan.paramRoutesByNode.assign(snapshot.nodes.size(), PlanRange{});
         for (size_t nodeIndex = 0; nodeIndex < snapshot.nodes.size(); ++nodeIndex)
         {
            const auto& connections = paramConnectionsByNode[nodeIndex];
            if (connections.empty())
               continue;
            const auto& node = snapshot.nodes[nodeIndex];
            const WasmModuleAdapter* destAdapter = registry.adapterAt(node.typeIndex);
            const ParamTable table = destAdapter ? destAdapter->paramTable() : ParamTable{};
            const size_t begin = plan.paramRoutes.size();
            int audioRateParams = 0;
            for (int connIndex : connections)
            {
               const auto& conn = snapshot.connections[static_cast<size_t>(connIndex)];
               PlanParamRoute route;
               route.destNodeIndex = static_cast<int>(nodeIndex);
               route.paramId = paramIdOfPort(conn.destPortIndex);
               route.depth = std::isfinite(conn.modDepth) ? std::clamp(conn.modDepth, -1.0f, 1.0f) : 0.0f;
               if ((conn.modFlags & kModRouteBipolar) != 0)
                  route.flags |= kPlanRouteBipolar;
               route.curve = static_cast<uint8_t>(modCurveOf(conn.modFlags));
               RouteSource source;
               // Every cable keeps its route (ordinals must match the canvas); unusable ones stay silent.
               if (paramRouteUsable(conn))
               {
                  const WasmModuleAdapter* sourceAdapter = adapterOf(conn.sourceModuleId);
                  const auto outputs = sourceAdapter ? sourceAdapter->outputPorts() : std::span<const PortDescriptor>{};
                  if (conn.sourcePortIndex >= 0 && conn.sourcePortIndex < static_cast<int>(outputs.size()) &&
                      outputs[static_cast<size_t>(conn.sourcePortIndex)].unipolar)
                     route.flags |= kPlanRouteSourceUnipolar;
                  source.sourceId = conn.sourceModuleId;
                  source.fromAudio = conn.sourcePortType == PortType::Audio;
                  source.sourceOutput = signalOutputOrdinal(sourceAdapter, conn);
                  const auto feedback = feedbackLineByConnection.find(connIndex);
                  if (feedback != feedbackLineByConnection.end())
                     source.feedbackLine = feedback->second;
                  if (isStep(node.id))
                  {
                     const bool firstForParam =
                     std::none_of(plan.paramRoutes.begin() + static_cast<std::ptrdiff_t>(begin), plan.paramRoutes.end(),
                                  [&route](const PlanParamRoute& other)
                                  {
                                     return other.paramId == route.paramId && (other.flags & kPlanRouteAudioRate) != 0;
                                  });
                     if ((table[route.paramId].flags & kParamAudioRate) != 0)
                     {
                        route.flags |= kPlanRouteAudioRate;
                        audioRateParams += firstForParam ? 1 : 0;
                     }
                  }
                  else
                  {
                     // An event emitter runs before every step: it reads the value held from the last piece.
                     route.flags |= kPlanRouteHeld;
                     heldRoutesBySource[conn.sourceModuleId].push_back(static_cast<int>(plan.paramRoutes.size()));
                  }
               }
               plan.paramRoutes.push_back(route);
               routeSources.push_back(source);
            }
            plan.paramRoutesByNode[nodeIndex] = rangeSince(plan.paramRoutes, begin);
            plan.maxModulatedParams = std::max(plan.maxModulatedParams, static_cast<int>(table.size()));
            plan.maxAudioRateParams = std::max(plan.maxAudioRateParams, audioRateParams);
         }

         // Kahn's algorithm over audio and modulation steps, seeded in node order (deterministic).
         std::queue<int> ready;
         for (int id : stepModuleIds)
         {
            if (indegree[id] == 0)
               ready.push(id);
         }

         std::vector<int> topoModuleIds;
         while (!ready.empty())
         {
            const int id = ready.front();
            ready.pop();
            topoModuleIds.push_back(id);

            for (int child : stepChildrenBySource[id])
            {
               auto it = indegree.find(child);
               if (it != indegree.end() && --it->second == 0)
                  ready.push(child);
            }
         }

         if (topoModuleIds.size() != stepModuleIds.size())
         {
            plan.hasCycle = true;
            return;
         }

         std::unordered_map<int64_t, int> audioSlotByOutput; // audioOutputKey -> buffer slot
         std::unordered_map<int, int> modulationSlotByModuleId;
         std::unordered_map<int, int> slotRefCount;
         std::vector<int> freeSlots;
         int nextSlot = 0;

         // A slot the step reads (an input, a control signal) is never its output.
         auto acquireSlot = [&](const std::vector<int>& readSlots) -> int
         {
            for (auto it = freeSlots.begin(); it != freeSlots.end(); ++it)
            {
               if (std::find(readSlots.begin(), readSlots.end(), *it) == readSlots.end())
               {
                  const int slot = *it;
                  freeSlots.erase(it);
                  return slot;
               }
            }
            return nextSlot++;
         };

         auto releaseSlot = [&](int slot)
         {
            if (slot < 0)
               return;
            auto it = slotRefCount.find(slot);
            if (it == slotRefCount.end())
               return;
            if (--it->second == 0)
            {
               slotRefCount.erase(it);
               freeSlots.push_back(slot);
            }
         };

         // The signal of a placed step's output; invalid when the source has not run yet.
         auto signalOf = [&](int sourceId, bool fromAudio, int sourceOutput) -> PlanSignal
         {
            PlanSignal signal;
            if (fromAudio)
            {
               auto it = audioSlotByOutput.find(audioOutputKey(sourceId, sourceOutput));
               if (it != audioSlotByOutput.end())
               {
                  signal.slot = it->second;
                  signal.audio = 1;
               }
            }
            else
            {
               auto it = modulationSlotByModuleId.find(sourceId);
               if (it != modulationSlotByModuleId.end())
                  signal.slot = it->second + sourceOutput;
            }
            return signal;
         };
         auto edgeSignal = [&](const SignalEdge& edge)
         {
            return signalOf(edge.sourceId, audioModuleIds.count(edge.sourceId) != 0, edge.sourceOutput);
         };

         plan.pulseSourceNodeIndices = orderEventSources(snapshot, plan.pulseSourceNodeIndices, pulseInputsByDest);

         std::unordered_map<int, int> pulseScratchByModuleId;
         for (int scratch = 0; scratch < static_cast<int>(plan.pulseSourceNodeIndices.size()); ++scratch)
         {
            const int nodeIndex = plan.pulseSourceNodeIndices[static_cast<size_t>(scratch)];
            pulseScratchByModuleId[snapshot.nodes[static_cast<size_t>(nodeIndex)].id] = scratch;
         }

         // Appends the pulse scratch slots feeding `destModuleId` (below `beforeSlot` when >= 0).
         auto fillPulseScratchSlots = [&](PlanRange& range, bool& hasPulseCable, int destModuleId, int beforeSlot)
         {
            const size_t begin = plan.pulseScratchSlots.size();
            const auto pulseInputs = pulseInputsByDest.find(destModuleId);
            if (pulseInputs != pulseInputsByDest.end())
            {
               hasPulseCable = true;
               for (const auto& [sourceId, sourcePort] : pulseInputs->second)
               {
                  (void)sourcePort;
                  auto it = pulseScratchByModuleId.find(sourceId);
                  if (it != pulseScratchByModuleId.end() && (beforeSlot < 0 || it->second < beforeSlot))
                     plan.pulseScratchSlots.push_back(it->second);
               }
            }
            range = rangeSince(plan.pulseScratchSlots, begin);
         };

         plan.pulseSourcePlans.resize(plan.pulseSourceNodeIndices.size());
         for (int scratch = 0; scratch < static_cast<int>(plan.pulseSourceNodeIndices.size()); ++scratch)
         {
            EventSourcePlan& sourcePlan = plan.pulseSourcePlans[static_cast<size_t>(scratch)];
            sourcePlan.nodeIndex = plan.pulseSourceNodeIndices[static_cast<size_t>(scratch)];
            const int destId = snapshot.nodes[static_cast<size_t>(sourcePlan.nodeIndex)].id;
            // Only sources evaluated earlier this block can feed this one (cycles are cut here).
            fillPulseScratchSlots(sourcePlan.pulseSources, sourcePlan.hasPulseCable, destId, scratch);
         }

         // Note emitters, upstream-first: a processor reads only earlier scratch slots.
         plan.noteSourceNodeIndices = orderEventSources(snapshot, plan.noteSourceNodeIndices, noteInputsByDest);
         std::unordered_map<int, int> noteScratchByModuleId;
         // Modules that take notes without sounding them: what feeds only these is not played itself.
         std::unordered_set<int> noteProcessorIds;
         for (int slot = 0; slot < static_cast<int>(plan.noteSourceNodeIndices.size()); ++slot)
         {
            const auto& node = snapshot.nodes[static_cast<size_t>(plan.noteSourceNodeIndices[static_cast<size_t>(slot)])];
            noteScratchByModuleId[node.id] = slot;
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (adapter && adapter->audioRole() == WasmAudioRole::NoteProcessor)
               noteProcessorIds.insert(node.id);
         }

         plan.noteSourcePlans.resize(plan.noteSourceNodeIndices.size());
         for (int slot = 0; slot < static_cast<int>(plan.noteSourceNodeIndices.size()); ++slot)
         {
            EventSourcePlan& sourcePlan = plan.noteSourcePlans[static_cast<size_t>(slot)];
            sourcePlan.nodeIndex = plan.noteSourceNodeIndices[static_cast<size_t>(slot)];
            const auto& node = snapshot.nodes[static_cast<size_t>(sourcePlan.nodeIndex)];
            sourcePlan.isProcessor = noteProcessorIds.count(node.id) != 0;
            sourcePlan.noteSourceKey = noteSourceKeyOf(noteInputsByDest, noteScratchByModuleId, node.id);

            if (sourcePlan.isProcessor)
            {
               const auto noteInputs = noteInputsByDest.find(node.id);
               if (noteInputs == noteInputsByDest.end())
               {
                  plan.performanceNotesProcessed = true;
               }
               else
               {
                  sourcePlan.hasNoteCable = true;
                  const size_t begin = plan.noteScratchSlots.size();
                  for (const auto& [sourceId, sourcePort] : noteInputs->second)
                  {
                     auto scratch = noteScratchByModuleId.find(sourceId);
                     // Cycle edges (a later or equal slot) are dropped, like pulse cycles.
                     if (scratch == noteScratchByModuleId.end() || scratch->second >= slot)
                        continue;
                     const auto& sourceNode = snapshot.nodes[static_cast<size_t>(
                     plan.noteSourceNodeIndices[static_cast<size_t>(scratch->second)])];
                     plan.noteScratchSlots.push_back(scratch->second);
                     plan.notePortFilters.push_back(noteOutputOrdinal(registry.adapterAt(sourceNode.typeIndex), sourcePort));
                  }
                  sourcePlan.noteSources = rangeSince(plan.noteScratchSlots, begin);
               }
            }
            else
            {
               fillPulseScratchSlots(sourcePlan.pulseSources, sourcePlan.hasPulseCable, node.id, -1);
            }

            // An emitter whose Note cables all end in processors is not played itself.
            const auto dests = noteDestsBySource.find(node.id);
            if (dests != noteDestsBySource.end() && !dests->second.empty())
            {
               sourcePlan.reportsToMidiOut = std::any_of(dests->second.begin(), dests->second.end(),
                                                         [&](int destId)
                                                         {
                                                            const WasmModuleAdapter* dest = adapterOf(destId);
                                                            return noteProcessorIds.count(destId) == 0 &&
                                                                   !(dest && dest->audioRole() == WasmAudioRole::SceneController);
                                                         });
            }
         }

         // Appends the note scratch slots (and per-cable output filters) of the Note cables into `destModuleId`.
         auto fillNoteScratchSlots = [&](PlanRange& range, bool& hasNoteCable, int destModuleId)
         {
            const size_t begin = plan.noteScratchSlots.size();
            const auto noteInputs = noteInputsByDest.find(destModuleId);
            if (noteInputs != noteInputsByDest.end())
            {
               hasNoteCable = true;
               for (const auto& [sourceId, sourcePort] : noteInputs->second)
               {
                  auto scratch = noteScratchByModuleId.find(sourceId);
                  if (scratch == noteScratchByModuleId.end())
                     continue;
                  const auto& sourceNode = snapshot.nodes[static_cast<size_t>(
                  plan.noteSourceNodeIndices[static_cast<size_t>(scratch->second)])];
                  plan.noteScratchSlots.push_back(scratch->second);
                  plan.notePortFilters.push_back(noteOutputOrdinal(registry.adapterAt(sourceNode.typeIndex), sourcePort));
               }
            }
            range = rangeSince(plan.noteScratchSlots, begin);
         };

         // Snapshots modules: the emitters each one hears, and everything upstream of those.
         auto markSceneFeeders = [&plan](PlanRange notes, PlanRange pulses)
         {
            std::vector<int> pendingNotes;
            std::vector<int> pendingPulses;
            auto take = [](std::vector<int>& pending, std::span<const int> slots)
            {
               pending.insert(pending.end(), slots.begin(), slots.end());
            };
            take(pendingNotes, plan.noteScratchSlotsOf(notes));
            take(pendingPulses, plan.pulseScratchSlotsOf(pulses));
            while (!pendingNotes.empty() || !pendingPulses.empty())
            {
               const bool isNote = !pendingNotes.empty();
               std::vector<int>& pending = isNote ? pendingNotes : pendingPulses;
               const int slot = pending.back();
               pending.pop_back();
               EventSourcePlan& source = (isNote ? plan.noteSourcePlans : plan.pulseSourcePlans)[static_cast<size_t>(slot)];
               if (source.feedsScenes)
                  continue;
               source.feedsScenes = true;
               take(pendingNotes, plan.noteScratchSlotsOf(source.noteSources));
               take(pendingPulses, plan.pulseScratchSlotsOf(source.pulseSources));
            }
         };
         plan.sceneSources.resize(snapshot.sceneBanks.size());
         for (size_t bank = 0; bank < snapshot.sceneBanks.size(); ++bank)
         {
            SceneSourcePlan& sources = plan.sceneSources[bank];
            const int moduleId = snapshot.sceneBanks[bank].moduleId;
            fillNoteScratchSlots(sources.noteSources, sources.hasNoteCable, moduleId);
            fillPulseScratchSlots(sources.pulseSources, sources.hasPulseCable, moduleId, -1);
            markSceneFeeders(sources.noteSources, sources.pulseSources);
         }

         // Each feedback line's delayed signal gets a slot of its own (never handed out again).
         for (size_t line = 0; line < plan.feedbackLines.size(); ++line)
         {
            PlanSignal& delayed = plan.feedbackLines[line].delayed;
            delayed.audio = feedbackSources[line].fromAudio ? 1 : 0;
            delayed.slot = delayed.audio ? nextSlot++ : plan.modulationSlotCount++;
         }
         auto feedbackSignal = [&plan](int line)
         {
            return line >= 0 ? plan.feedbackLines[static_cast<size_t>(line)].delayed : PlanSignal{};
         };

         plan.steps.reserve(topoModuleIds.size());
         std::vector<int> readSlots;
         std::unordered_map<int, int> latencyByModuleId; // placed steps' output latency

         for (int moduleId : topoModuleIds)
         {
            const int nodeIndex = nodeOf(moduleId);
            if (nodeIndex < 0)
               continue;

            const auto& node = snapshot.nodes[static_cast<size_t>(nodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            PlanStep step;
            step.nodeIndex = nodeIndex;
            step.moduleId = moduleId;
            step.typeIndex = node.typeIndex;
            if (adapter)
               step.audioRole = adapter->audioRole();
            step.kind = modulationModuleIds.count(moduleId) ? PlanStepKind::Modulation : PlanStepKind::Audio;
            readSlots.clear();

            const auto audioInputs = audioInputsByDest.find(moduleId);
            {
               const size_t begin = plan.audioInputSlots.size();
               int slowestInput = 0;
               if (audioInputs != audioInputsByDest.end())
               {
                  for (const SignalEdge& edge : audioInputs->second)
                  {
                     // Feedback inputs are already late by design and take no part in compensation.
                     int inputLatency = -1;
                     if (edge.feedbackLine < 0)
                     {
                        const auto latency = latencyByModuleId.find(edge.sourceId);
                        inputLatency = latency != latencyByModuleId.end() ? latency->second : 0;
                        slowestInput = std::max(slowestInput, inputLatency);
                     }
                     int slot = feedbackSignal(edge.feedbackLine).slot;
                     if (edge.feedbackLine < 0)
                     {
                        auto slotIt = audioSlotByOutput.find(audioOutputKey(edge.sourceId, edge.sourceOutput));
                        if (slotIt == audioSlotByOutput.end())
                           continue;
                        slot = slotIt->second;
                     }
                     plan.audioInputSlots.push_back(slot);
                     plan.audioInputPorts.push_back(edge.destPort);
                     plan.audioInputMix.push_back(channelMixFor(adapter, edge.destPort));
                     plan.audioInputDelays.push_back(inputLatency); // the input's latency until slowestInput is known
                     readSlots.push_back(slot);
                  }
               }
               step.audioInputs = rangeSince(plan.audioInputSlots, begin);
               // Faster inputs wait for the slowest one; the step adds its own latency on top.
               for (size_t i = begin; i < plan.audioInputDelays.size(); ++i)
               {
                  int& delay = plan.audioInputDelays[i];
                  delay = delay < 0 ? 0 : std::min(slowestInput - delay, kMaxLatencyCompensationFrames);
                  plan.compensationFrames += delay;
               }
               step.latency = slowestInput + (adapter ? std::max(0, adapter->latencySamples(snapshot.paramsFor(node))) : 0);
               latencyByModuleId[moduleId] = step.latency;
               plan.maxAudioFanIn = std::max(plan.maxAudioFanIn, static_cast<int>(step.audioInputs.count));
            }

            const auto modInputs = modulationInputsByDest.find(moduleId);
            {
               const size_t begin = plan.modulationInputs.size();
               if (modInputs != modulationInputsByDest.end())
               {
                  for (const SignalEdge& edge : modInputs->second)
                  {
                     const PlanSignal signal = edge.feedbackLine >= 0 ? feedbackSignal(edge.feedbackLine) : edgeSignal(edge);
                     if (!signal.valid())
                        continue;
                     plan.modulationInputs.push_back(signal);
                     if (signal.audio)
                        readSlots.push_back(signal.slot);
                  }
               }
               step.modulationSources = rangeSince(plan.modulationInputs, begin);
            }

            // Cables onto this step's controls: their sources ran earlier in the order.
            const PlanRange routes = plan.paramRoutesByNode[static_cast<size_t>(nodeIndex)];
            for (uint32_t r = routes.begin; r < routes.begin + routes.count; ++r)
            {
               const RouteSource& source = routeSources[r];
               if (source.sourceId < 0)
                  continue;
               plan.paramRoutes[r].source = source.feedbackLine >= 0
                                            ? feedbackSignal(source.feedbackLine)
                                            : signalOf(source.sourceId, source.fromAudio, source.sourceOutput);
               if (plan.paramRoutes[r].source.audio)
                  readSlots.push_back(plan.paramRoutes[r].source.slot);
            }

            fillNoteScratchSlots(step.noteSources, step.hasNoteCable, moduleId);
            step.noteSourceKey = noteSourceKeyOf(noteInputsByDest, noteScratchByModuleId, moduleId);
            fillPulseScratchSlots(step.pulseSources, step.hasPulseCable, moduleId, -1);

            if (step.kind == PlanStepKind::Modulation)
            {
               // Dedicated: a modulation signal is read by any later step and by held routes.
               step.outBufferSlot = plan.modulationSlotCount;
               step.modulationOutputs = modulationOutputCount(adapter);
               plan.modulationSlotCount += step.modulationOutputs;
               modulationSlotByModuleId[moduleId] = step.outBufferSlot;
            }
            else
            {
               // One slot per Audio output; each is released after the last cable from it is read.
               step.outBufferSlot = acquireSlot(readSlots);
               audioSlotByOutput[audioOutputKey(moduleId, 0)] = step.outBufferSlot;
               slotRefCount[step.outBufferSlot] += cablesByAudioOutput[audioOutputKey(moduleId, 0)];

               const size_t auxBegin = plan.auxOutputSlots.size();
               const int outputs = audioOutputCount(adapter);
               for (int ordinal = 1; ordinal < outputs; ++ordinal)
               {
                  const int slot = acquireSlot(readSlots);
                  plan.auxOutputSlots.push_back(slot);
                  audioSlotByOutput[audioOutputKey(moduleId, ordinal)] = slot;
                  slotRefCount[slot] += cablesByAudioOutput[audioOutputKey(moduleId, ordinal)];
               }
               step.auxOutputs = rangeSince(plan.auxOutputSlots, auxBegin);
            }

            // Routes from this step into event emitters: sampled as soon as it has run.
            const size_t heldBegin = plan.heldRouteIndices.size();
            const auto held = heldRoutesBySource.find(moduleId);
            if (held != heldRoutesBySource.end())
            {
               for (int r : held->second)
               {
                  const RouteSource& source = routeSources[static_cast<size_t>(r)];
                  plan.paramRoutes[static_cast<size_t>(r)].source = signalOf(source.sourceId, source.fromAudio,
                                                                             source.sourceOutput);
                  plan.heldRouteIndices.push_back(r);
               }
            }
            step.heldRoutes = rangeSince(plan.heldRouteIndices, heldBegin);

            // Feedback cables from this step: the engine copies its output into their rings.
            const size_t feedbackBegin = plan.feedbackLineIndices.size();
            for (size_t line = 0; line < plan.feedbackLines.size(); ++line)
            {
               PlanFeedbackLine& feedback = plan.feedbackLines[line];
               if (feedback.sourceModuleId != moduleId)
                  continue;
               feedback.source = signalOf(moduleId, feedbackSources[line].fromAudio, feedbackSources[line].sourceOutput);
               plan.feedbackLineIndices.push_back(static_cast<int>(line));
            }
            step.feedbackWrites = rangeSince(plan.feedbackLineIndices, feedbackBegin);

            if (step.audioRole == WasmAudioRole::Sink)
            {
               plan.outputNodeIndex = nodeIndex;
               plan.outputBufferSlot = step.outBufferSlot;
               plan.outputLatency = step.latency;
            }

            plan.steps.push_back(step);

            // Release every audio slot this step read: one reference per cable (audio, Mod port, control).
            for (uint32_t i = 0; i < step.audioInputs.count; ++i)
               releaseSlot(plan.audioInputSlots[step.audioInputs.begin + i]);
            for (const PlanSignal& signal : plan.modulationInputsOf(step))
            {
               if (signal.audio)
                  releaseSlot(signal.slot);
            }
            for (uint32_t r = routes.begin; r < routes.begin + routes.count; ++r)
            {
               if (plan.paramRoutes[r].source.audio)
                  releaseSlot(plan.paramRoutes[r].source.slot);
            }
         }

         ModuleEdges audioChildrenBySource;
         for (const auto& [destId, edges] : audioInputsByDest)
         {
            for (const SignalEdge& edge : edges)
            {
               if (edge.feedbackLine < 0)
                  audioChildrenBySource[edge.sourceId].push_back(destId);
            }
         }
         planReleaseEnvelopes(snapshot, plan, audioChildrenBySource, stepChildrenBySource, noteInputsByDest);

         plan.bufferSlotCount = nextSlot;
         plan.valid = plan.outputBufferSlot >= 0;
      }

   } // namespace wasm
} // namespace bespoke
