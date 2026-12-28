/**
 * BespokeSynth WASM - AudioGraphSnapshot wire format
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/WasmModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>
#include <unordered_map>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr uint32_t kMagic = 0x41475342u; // "BSGA"
         constexpr uint32_t kClipMagic = 0x43475342u; // "BSGC"

         static_assert(std::is_trivially_copyable<AudioGraphNode>::value, "AudioGraphNode is copied verbatim");
         static_assert(std::is_trivially_copyable<AudioGraphConnection>::value, "AudioGraphConnection is copied verbatim");
         static_assert(std::is_trivially_copyable<PlanStep>::value, "PlanStep is copied verbatim");
         static_assert(std::is_trivially_copyable<EventSourcePlan>::value, "EventSourcePlan is copied verbatim");
         static_assert(std::is_trivially_copyable<GraphMusicScale>::value, "GraphMusicScale is copied verbatim");
         static_assert(std::is_trivially_copyable<PlanSignal>::value, "PlanSignal is copied verbatim");
         static_assert(std::is_trivially_copyable<PlanParamRoute>::value, "PlanParamRoute is copied verbatim");
         static_assert(std::is_trivially_copyable<PlanFeedbackLine>::value, "PlanFeedbackLine is copied verbatim");
         static_assert(std::is_trivially_copyable<SceneBank>::value, "SceneBank is copied verbatim");
         static_assert(std::is_trivially_copyable<SceneTarget>::value, "SceneTarget is copied verbatim");
         static_assert(std::is_trivially_copyable<SceneSourcePlan>::value, "SceneSourcePlan is copied verbatim");
         static_assert(std::is_trivially_copyable<NoteExpression>::value, "NoteExpression is copied verbatim");

         class Writer
         {
         public:
            explicit Writer(std::vector<uint8_t>& out)
            : mOut(out)
            {
            }

            void bytes(const void* data, size_t size)
            {
               if (size == 0)
                  return;
               const auto* src = static_cast<const uint8_t*>(data);
               mOut.insert(mOut.end(), src, src + size);
            }

            template <typename T>
            void value(const T& v)
            {
               static_assert(std::is_trivially_copyable<T>::value, "POD only");
               bytes(&v, sizeof(T));
            }

            template <typename T>
            void array(const std::vector<T>& values)
            {
               value(static_cast<uint32_t>(values.size()));
               bytes(values.data(), values.size() * sizeof(T));
            }

            void string(const std::string& s)
            {
               value(static_cast<uint32_t>(s.size()));
               bytes(s.data(), s.size());
            }

         private:
            std::vector<uint8_t>& mOut;
         };

         class Reader
         {
         public:
            Reader(const uint8_t* data, size_t length)
            : mData(data)
            , mLength(length)
            {
            }

            bool ok() const { return mOk; }

            bool bytes(void* dst, size_t size)
            {
               if (!mOk || size > mLength - mPos)
               {
                  mOk = false;
                  return false;
               }
               if (size > 0)
                  std::memcpy(dst, mData + mPos, size);
               mPos += size;
               return true;
            }

            template <typename T>
            bool value(T& v)
            {
               return bytes(&v, sizeof(T));
            }

            template <typename T>
            bool array(std::vector<T>& values)
            {
               uint32_t count = 0;
               // Divide, not multiply: size_t is 32 bits on wasm32, so count * sizeof(T) can wrap.
               if (!value(count) || static_cast<size_t>(count) > (mLength - mPos) / sizeof(T))
               {
                  mOk = false;
                  return false;
               }
               values.resize(count);
               return bytes(values.data(), static_cast<size_t>(count) * sizeof(T));
            }

            bool string(std::string& s)
            {
               uint32_t size = 0;
               if (!value(size) || size > mLength - mPos)
               {
                  mOk = false;
                  return false;
               }
               s.assign(reinterpret_cast<const char*>(mData + mPos), size);
               mPos += size;
               return true;
            }

         private:
            const uint8_t* mData;
            size_t mLength;
            size_t mPos = 0;
            bool mOk = true;
         };

         void writeNoteClip(Writer& w, const NoteClip& clip)
         {
            w.value(clip.revision);
            w.value(clip.length);
            w.value(clip.maxNoteLength);
            w.array(clip.notes);
            w.array(clip.expressions);
         }

         /** Null unless the bytes are a clip as makeNoteClip leaves it: the player searches the notes. */
         std::shared_ptr<const NoteClip> readNoteClip(Reader& r)
         {
            auto clip = std::make_shared<NoteClip>();
            r.value(clip->revision);
            r.value(clip->length);
            r.value(clip->maxNoteLength);
            r.array(clip->notes);
            r.array(clip->expressions);
            return r.ok() && clip->revision != 0 && noteClipIsNormal(*clip) ? clip : nullptr;
         }

         bool rangeOk(PlanRange range, size_t listSize)
         {
            return range.begin <= listSize && range.count <= listSize - range.begin;
         }

         bool slotsBelow(const std::vector<int>& slots, int limit)
         {
            return std::all_of(slots.begin(), slots.end(), [limit](int slot)
                               {
                                  return slot >= -1 && slot < limit;
                               });
         }

         /**
          * The engine indexes nodes, flat input lists and event scratch straight from the plan,
          * so a damaged snapshot must not reach it.
          */
         bool planIsWellFormed(const AudioGraphSnapshot& graph)
         {
            const AudioProcessPlan& plan = graph.processPlan;
            const int nodeCount = static_cast<int>(graph.nodes.size());
            auto nodeOk = [nodeCount](int index)
            {
               return index >= -1 && index < nodeCount;
            };
            if (!nodeOk(plan.outputNodeIndex) || plan.bufferSlotCount < 0 || plan.modulationSlotCount < 0 ||
                plan.maxAudioFanIn < 0)
               return false;
            const size_t audioInputs = plan.audioInputSlots.size();
            if (plan.audioInputPorts.size() != audioInputs || plan.audioInputMix.size() != audioInputs ||
                plan.audioInputDelays.size() != audioInputs ||
                plan.notePortFilters.size() != plan.noteScratchSlots.size())
               return false;
            if (!slotsBelow(plan.noteScratchSlots, static_cast<int>(plan.noteSourcePlans.size())) ||
                !slotsBelow(plan.pulseScratchSlots, static_cast<int>(plan.pulseSourceNodeIndices.size())))
               return false;
            for (const PlanStep& step : plan.steps)
            {
               if (step.nodeIndex < 0 || step.nodeIndex >= nodeCount || !rangeOk(step.audioInputs, audioInputs) ||
                   static_cast<int>(step.audioInputs.count) > plan.maxAudioFanIn ||
                   !rangeOk(step.modulationSources, plan.modulationInputs.size()) ||
                   !rangeOk(step.heldRoutes, plan.heldRouteIndices.size()) ||
                   !rangeOk(step.feedbackWrites, plan.feedbackLineIndices.size()) ||
                   !rangeOk(step.releaseEnvelopes, plan.releaseEnvelopeNodes.size()) ||
                   (step.kind != PlanStepKind::Audio && step.kind != PlanStepKind::Modulation) ||
                   step.modulationOutputs < 0 || step.modulationOutputs > 1 + kMaxAuxModulationOutputs ||
                   !rangeOk(step.noteSources, plan.noteScratchSlots.size()) ||
                   !rangeOk(step.pulseSources, plan.pulseScratchSlots.size()) ||
                   !rangeOk(step.auxOutputs, plan.auxOutputSlots.size()))
                  return false;
            }
            if (!slotsBelow(plan.auxOutputSlots, plan.bufferSlotCount))
               return false;
            for (const auto* plans : { &plan.noteSourcePlans, &plan.pulseSourcePlans })
            {
               for (const EventSourcePlan& source : *plans)
               {
                  if (!nodeOk(source.nodeIndex) || !rangeOk(source.noteSources, plan.noteScratchSlots.size()) ||
                      !rangeOk(source.pulseSources, plan.pulseScratchSlots.size()))
                     return false;
               }
            }
            if (plan.noteSourcePlans.size() != plan.noteSourceNodeIndices.size())
               return false;
            // Control signals and param routes: slots in range, routes per node within the route list.
            auto signalOk = [&plan](const PlanSignal& signal)
            {
               const int limit = signal.audio ? plan.bufferSlotCount : plan.modulationSlotCount;
               return signal.slot >= -1 && signal.slot < limit;
            };
            if (!std::all_of(plan.modulationInputs.begin(), plan.modulationInputs.end(), signalOk) ||
                plan.paramRoutesByNode.size() > graph.nodes.size() || plan.maxModulatedParams < 0 ||
                plan.maxAudioRateParams < 0 || plan.maxModulatedParams > kModDepthParamBase ||
                plan.maxAudioRateParams > plan.maxModulatedParams)
               return false;
            for (const PlanParamRoute& route : plan.paramRoutes)
            {
               if (!signalOk(route.source) || !nodeOk(route.destNodeIndex) || !std::isfinite(route.depth) ||
                   route.curve >= kModCurveCount)
                  return false;
            }
            for (const PlanRange& range : plan.paramRoutesByNode)
            {
               if (!rangeOk(range, plan.paramRoutes.size()) || range.count > static_cast<uint32_t>(kMaxModRoutesPerModule))
                  return false;
            }
            if (!slotsBelow(plan.heldRouteIndices, static_cast<int>(plan.paramRoutes.size())))
               return false;
            // Latency compensation: each delay bounded, and their sum is what sizes the engine's rings.
            int64_t compensation = 0;
            for (int delay : plan.audioInputDelays)
            {
               if (delay < 0 || delay > kMaxLatencyCompensationFrames)
                  return false;
               compensation += delay;
            }
            if (compensation != plan.compensationFrames || plan.outputLatency < 0)
               return false;
            // Feedback lines: both ends one kind of slot, the delayed one always present.
            for (const PlanFeedbackLine& line : plan.feedbackLines)
            {
               if (!signalOk(line.source) || !signalOk(line.delayed) || !line.delayed.valid() ||
                   (line.source.valid() && line.source.audio != line.delayed.audio))
                  return false;
            }
            if (!std::all_of(plan.feedbackLineIndices.begin(), plan.feedbackLineIndices.end(),
                             [&plan](int line)
                             {
                                return line >= 0 && line < static_cast<int>(plan.feedbackLines.size());
                             }))
               return false;
            for (const auto* indices : { &plan.noteSourceNodeIndices, &plan.pulseSourceNodeIndices, &plan.nodeIndexByModuleId,
                                         &plan.releaseEnvelopeNodes })
            {
               if (!std::all_of(indices->begin(), indices->end(), nodeOk))
                  return false;
            }
            // Snapshots: every bank's rows inside the value list, targets in order (the engine searches them).
            if (plan.sceneSources.size() != graph.sceneBanks.size())
               return false;
            for (const SceneSourcePlan& source : plan.sceneSources)
            {
               if (!rangeOk(source.noteSources, plan.noteScratchSlots.size()) ||
                   !rangeOk(source.pulseSources, plan.pulseScratchSlots.size()))
                  return false;
            }
            for (const SceneBank& bank : graph.sceneBanks)
            {
               if (bank.nodeIndex < 0 || bank.nodeIndex >= nodeCount || bank.targets.count > static_cast<uint32_t>(kMaxSceneTargets) ||
                   !rangeOk(bank.targets, graph.sceneTargets.size()) ||
                   !rangeOk({ bank.valueBegin, bank.targets.count * static_cast<uint32_t>(kMaxSceneSlots) }, graph.sceneValues.size()))
                  return false;
               const auto first = graph.sceneTargets.begin() + static_cast<std::ptrdiff_t>(bank.targets.begin);
               if (!std::is_sorted(first, first + static_cast<std::ptrdiff_t>(bank.targets.count), sceneTargetBefore))
                  return false;
            }
            return true;
         }

         uint32_t mixAbi(uint32_t hash, uint32_t value)
         {
            // FNV-1a over 32-bit words; only needs to differ when a layout does.
            hash ^= value;
            return hash * 16777619u;
         }
      }

      uint32_t audioGraphWireAbi()
      {
         uint32_t hash = 2166136261u;
         hash = mixAbi(hash, kAudioGraphWireVersion);
         hash = mixAbi(hash, sizeof(AudioGraphNode));
         hash = mixAbi(hash, sizeof(AudioGraphConnection));
         hash = mixAbi(hash, sizeof(PlanStep));
         hash = mixAbi(hash, sizeof(EventSourcePlan));
         hash = mixAbi(hash, sizeof(GraphMusicScale));
         hash = mixAbi(hash, sizeof(WasmNoteEvent));
         hash = mixAbi(hash, sizeof(PlanRange));
         hash = mixAbi(hash, sizeof(PlanChannelMix));
         hash = mixAbi(hash, sizeof(PlanSignal));
         hash = mixAbi(hash, sizeof(PlanParamRoute));
         hash = mixAbi(hash, sizeof(PlanFeedbackLine));
         hash = mixAbi(hash, sizeof(SceneBank));
         hash = mixAbi(hash, sizeof(SceneTarget));
         hash = mixAbi(hash, sizeof(SceneSourcePlan));
         hash = mixAbi(hash, sizeof(ClipNote));
         hash = mixAbi(hash, sizeof(NoteExpression));
         return hash;
      }

      void encodeAudioGraphSnapshot(const AudioGraphSnapshot& graph, std::vector<uint8_t>& out)
      {
         out.clear();
         Writer w(out);
         w.value(kMagic);
         w.value(audioGraphWireAbi());
         w.value(graph.generation);
         w.value(graph.topology);
         w.value(graph.paramSeq);

         w.value(static_cast<uint8_t>(graph.transportPlaying ? 1 : 0));
         w.value(graph.transportBPM);
         w.value(graph.musicScale);

         // Type ids for every type index the snapshot uses, keyed by the sender's index.
         auto& registry = WasmModuleAdapterRegistry::instance();
         std::vector<int> typeIndices;
         for (const auto& node : graph.nodes)
         {
            if (node.typeIndex >= 0 &&
                std::find(typeIndices.begin(), typeIndices.end(), node.typeIndex) == typeIndices.end())
               typeIndices.push_back(node.typeIndex);
         }
         w.value(static_cast<uint32_t>(typeIndices.size()));
         for (int typeIndex : typeIndices)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(typeIndex);
            w.value(static_cast<int32_t>(typeIndex));
            w.string(adapter ? adapter->typeId() : "");
         }

         w.array(graph.nodes);
         w.array(graph.connections);
         w.array(graph.paramArena);
         w.array(graph.sceneBanks);
         w.array(graph.sceneTargets);
         w.array(graph.sceneValues);
         w.value(static_cast<uint32_t>(graph.noteClips.size()));
         for (const GraphNoteClip& entry : graph.noteClips)
         {
            w.value(entry.moduleId);
            writeNoteClip(w, *entry.clip);
         }

         const AudioProcessPlan& plan = graph.processPlan;
         w.value(static_cast<uint8_t>(plan.valid ? 1 : 0));
         w.value(static_cast<uint8_t>(plan.hasCycle ? 1 : 0));
         w.value(static_cast<uint8_t>(plan.performanceNotesProcessed ? 1 : 0));
         w.value(static_cast<int32_t>(plan.outputNodeIndex));
         w.value(static_cast<int32_t>(plan.outputBufferSlot));
         w.value(static_cast<int32_t>(plan.bufferSlotCount));
         w.value(static_cast<int32_t>(plan.modulationSlotCount));
         w.value(static_cast<int32_t>(plan.maxAudioFanIn));
         w.value(static_cast<int32_t>(plan.maxModulatedParams));
         w.value(static_cast<int32_t>(plan.maxAudioRateParams));
         w.value(static_cast<int32_t>(plan.compensationFrames));
         w.value(static_cast<int32_t>(plan.outputLatency));
         w.array(plan.steps);
         w.array(plan.noteSourceNodeIndices);
         w.array(plan.noteSourcePlans);
         w.array(plan.pulseSourceNodeIndices);
         w.array(plan.pulseSourcePlans);
         w.array(plan.nodeIndexByModuleId);
         w.array(plan.audioInputSlots);
         w.array(plan.audioInputPorts);
         w.array(plan.audioInputMix);
         w.array(plan.audioInputDelays);
         w.array(plan.modulationInputs);
         w.array(plan.noteScratchSlots);
         w.array(plan.notePortFilters);
         w.array(plan.pulseScratchSlots);
         w.array(plan.auxOutputSlots);
         w.array(plan.paramRoutes);
         w.array(plan.paramRoutesByNode);
         w.array(plan.heldRouteIndices);
         w.array(plan.feedbackLines);
         w.array(plan.feedbackLineIndices);
         w.array(plan.releaseEnvelopeNodes);
         w.array(plan.sceneSources);
      }

      bool decodeAudioGraphSnapshot(const uint8_t* bytes,
                                    size_t length,
                                    AudioGraphSnapshot& graph,
                                    std::string& error)
      {
         if (!bytes)
         {
            error = "no snapshot bytes";
            return false;
         }
         Reader r(bytes, length);
         uint32_t magic = 0;
         uint32_t abi = 0;
         if (!r.value(magic) || magic != kMagic)
         {
            error = "not an audio graph snapshot";
            return false;
         }
         if (!r.value(abi) || abi != audioGraphWireAbi())
         {
            error = "snapshot ABI mismatch (UI and audio modules are from different builds)";
            return false;
         }

         AudioGraphSnapshot decoded;
         r.value(decoded.generation);
         r.value(decoded.topology);
         r.value(decoded.paramSeq);
         uint8_t playing = 0;
         r.value(playing);
         decoded.transportPlaying = playing != 0;
         r.value(decoded.transportBPM);
         r.value(decoded.musicScale);

         auto& registry = WasmModuleAdapterRegistry::instance();
         std::unordered_map<int, int> localTypeIndex;
         uint32_t typeCount = 0;
         r.value(typeCount);
         for (uint32_t i = 0; i < typeCount && r.ok(); ++i)
         {
            int32_t remoteIndex = -1;
            std::string typeId;
            r.value(remoteIndex);
            r.string(typeId);
            localTypeIndex[remoteIndex] = registry.typeIndexFor(typeId);
         }
         auto mapType = [&localTypeIndex](int remoteIndex)
         {
            auto it = localTypeIndex.find(remoteIndex);
            return it == localTypeIndex.end() ? -1 : it->second;
         };

         r.array(decoded.nodes);
         r.array(decoded.connections);
         r.array(decoded.paramArena);
         r.array(decoded.sceneBanks);
         r.array(decoded.sceneTargets);
         r.array(decoded.sceneValues);
         uint32_t clipCount = 0;
         r.value(clipCount);
         for (uint32_t i = 0; i < clipCount && r.ok(); ++i)
         {
            GraphNoteClip entry;
            r.value(entry.moduleId);
            entry.clip = readNoteClip(r);
            if (r.ok() && !entry.clip)
            {
               error = "malformed note clip in audio graph snapshot";
               return false;
            }
            decoded.noteClips.push_back(std::move(entry));
         }

         AudioProcessPlan& plan = decoded.processPlan;
         uint8_t valid = 0;
         uint8_t hasCycle = 0;
         uint8_t performanceNotes = 0;
         int32_t outputNodeIndex = -1;
         int32_t outputBufferSlot = -1;
         int32_t bufferSlotCount = 0;
         int32_t modulationSlotCount = 0;
         int32_t maxAudioFanIn = 0;
         int32_t maxModulatedParams = 0;
         int32_t maxAudioRateParams = 0;
         int32_t compensationFrames = 0;
         int32_t outputLatency = 0;
         r.value(valid);
         r.value(hasCycle);
         r.value(performanceNotes);
         r.value(outputNodeIndex);
         r.value(outputBufferSlot);
         r.value(bufferSlotCount);
         r.value(modulationSlotCount);
         r.value(maxAudioFanIn);
         r.value(maxModulatedParams);
         r.value(maxAudioRateParams);
         r.value(compensationFrames);
         r.value(outputLatency);
         r.array(plan.steps);
         r.array(plan.noteSourceNodeIndices);
         r.array(plan.noteSourcePlans);
         r.array(plan.pulseSourceNodeIndices);
         r.array(plan.pulseSourcePlans);
         r.array(plan.nodeIndexByModuleId);
         r.array(plan.audioInputSlots);
         r.array(plan.audioInputPorts);
         r.array(plan.audioInputMix);
         r.array(plan.audioInputDelays);
         r.array(plan.modulationInputs);
         r.array(plan.noteScratchSlots);
         r.array(plan.notePortFilters);
         r.array(plan.pulseScratchSlots);
         r.array(plan.auxOutputSlots);
         r.array(plan.paramRoutes);
         r.array(plan.paramRoutesByNode);
         r.array(plan.heldRouteIndices);
         r.array(plan.feedbackLines);
         r.array(plan.feedbackLineIndices);
         r.array(plan.releaseEnvelopeNodes);
         r.array(plan.sceneSources);
         if (!r.ok())
         {
            error = "truncated audio graph snapshot";
            return false;
         }
         plan.valid = valid != 0;
         plan.hasCycle = hasCycle != 0;
         plan.performanceNotesProcessed = performanceNotes != 0;
         plan.outputNodeIndex = outputNodeIndex;
         plan.outputBufferSlot = outputBufferSlot;
         plan.bufferSlotCount = bufferSlotCount;
         plan.modulationSlotCount = modulationSlotCount;
         plan.maxAudioFanIn = maxAudioFanIn;
         plan.maxModulatedParams = maxModulatedParams;
         plan.maxAudioRateParams = maxAudioRateParams;
         plan.compensationFrames = compensationFrames;
         plan.outputLatency = outputLatency;

         for (auto& node : decoded.nodes)
         {
            node.typeIndex = mapType(node.typeIndex);
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (!adapter)
               continue; // a type this build lacks plays silence, like a placeholder
            // A param-less node (transport, scale) still gets an aligned offset, possibly past the arena end.
            if (node.paramSize != adapter->paramsSize() ||
                (node.paramSize > 0 &&
                 static_cast<size_t>(node.paramOffset) + node.paramSize > decoded.paramArena.size()))
            {
               error = std::string("params size mismatch for ") + adapter->typeId();
               return false;
            }
            if (void* params = decoded.paramsFor(node))
               adapter->rebindParams(node.id, params);
         }
         bindNoteClips(decoded);
         for (auto& step : plan.steps)
            step.typeIndex = mapType(step.typeIndex);
         if (!planIsWellFormed(decoded))
         {
            error = "malformed audio graph snapshot";
            return false;
         }

         graph = std::move(decoded);
         return true;
      }

      bool encodeNoteClipUpdate(const AudioGraphSnapshot& graph, int moduleId, std::vector<uint8_t>& out)
      {
         out.clear();
         for (const GraphNoteClip& entry : graph.noteClips)
         {
            if (entry.moduleId != moduleId)
               continue;
            Writer w(out);
            w.value(kClipMagic);
            w.value(audioGraphWireAbi());
            w.value(graph.topology);
            w.value(graph.generation);
            w.value(entry.moduleId);
            writeNoteClip(w, *entry.clip);
            return true;
         }
         return false;
      }

      bool decodeNoteClipUpdate(const uint8_t* bytes, size_t length, NoteClipUpdate& update, std::string& error)
      {
         Reader r(bytes, bytes ? length : 0);
         uint32_t magic = 0;
         uint32_t abi = 0;
         NoteClipUpdate decoded;
         r.value(magic);
         r.value(abi);
         r.value(decoded.topology);
         r.value(decoded.generation);
         r.value(decoded.moduleId);
         if (!r.ok() || magic != kClipMagic || abi != audioGraphWireAbi())
         {
            error = "not a note clip update of this build";
            return false;
         }
         decoded.clip = readNoteClip(r);
         if (!decoded.clip)
         {
            error = "malformed note clip update";
            return false;
         }
         update = std::move(decoded);
         return true;
      }

   } // namespace wasm
} // namespace bespoke
