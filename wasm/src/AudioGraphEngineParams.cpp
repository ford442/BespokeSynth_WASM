/**
 * BespokeSynth WASM - Audio graph processor: live params, the param queue and smoothers
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      bool AudioGraphEngine::queueParamChange(const ParamChange& change)
      {
         const uint32_t write = mParamWriteIndex.load(std::memory_order_relaxed);
         const uint32_t nextWrite = (write + 1) % kParamQueueCapacity;
         if (nextWrite == mParamReadIndex.load(std::memory_order_acquire))
         {
            mParamChangesDropped.fetch_add(1, std::memory_order_relaxed);
            return false;
         }
         mScratch->paramQueue[write] = change;
         mParamWriteIndex.store(nextWrite, std::memory_order_release);
         return true;
      }

      void AudioGraphEngine::applyQueuedParams(const AudioGraphSnapshot& graph)
      {
         adoptSnapshot(graph);
         drainParamQueue(graph);
         if (!mLivePlaying)
            releaseScenes(graph);
      }

      const void* AudioGraphEngine::liveParamsFor(const AudioGraphSnapshot& graph, const AudioGraphNode& node) const
      {
         if (!mLiveParamsValid)
            return graph.paramsFor(node);
         if (node.paramSize == 0 || static_cast<size_t>(node.paramOffset) + node.paramSize > mLiveParams.size())
            return nullptr;
         return mLiveParams.data() + node.paramOffset;
      }

      void* AudioGraphEngine::writableLiveParamsFor(const AudioGraphSnapshot& graph, const AudioGraphNode& node)
      {
         if (!mLiveParamsValid)
            return nullptr; // untracked snapshot: params are read-only
         return const_cast<void*>(static_cast<const AudioGraphEngine*>(this)->liveParamsFor(graph, node));
      }

      bool AudioGraphEngine::liveParamValue(const AudioGraphSnapshot& graph, int moduleId, ParamId paramId, float& value) const
      {
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         if (moduleId < 0 || static_cast<size_t>(moduleId) >= byModule.size() || byModule[static_cast<size_t>(moduleId)] < 0)
            return false;
         const AudioGraphNode& node = graph.nodes[static_cast<size_t>(byModule[static_cast<size_t>(moduleId)])];
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
         const std::vector<uint8_t>& arena = mLiveParamsValid ? mLiveParams : graph.paramArena;
         if (!adapter || paramId >= adapter->paramTable().size() || static_cast<size_t>(node.paramOffset) + node.paramSize > arena.size())
            return false;
         value = readParam(arena.data() + node.paramOffset, adapter->paramTable()[paramId]);
         return true;
      }

      void AudioGraphEngine::adoptSnapshot(const AudioGraphSnapshot& graph)
      {
         if (graph.generation == 0)
         {
            // Untracked (tests, offline): the snapshot is the truth every block.
            mAdoptedGraph = &graph;
            mAdoptedGeneration = 0;
            mLiveParamsValid = false;
            mScenesReady = false;
            mRouteDepthsLive = false;
            mLivePlaying = graph.transportPlaying;
            mLiveBpm = graph.transportBPM;
            return;
         }
         const bool adopted = mAdoptedGraph == &graph && mAdoptedGeneration == graph.generation && mLiveParamsValid;
         if (adopted || adoptNoteClips(graph))
         {
            if (!mScenesReady && !mSceneBanks.empty())
               adoptScenes(graph, false); // the same graph was prepared again
            return;
         }

         mAdoptedGraph = &graph;
         mAdoptedGeneration = graph.generation;
         mAdoptedTopology = graph.topology;
         mAdoptedParamSeq = graph.paramSeq;
         releaseOrphanedMidiOut(graph);
         mLivePlaying = graph.transportPlaying;
         mLiveBpm = graph.transportBPM;
         for (auto& smoother : mScratch->smoothers)
            smoother.active = false;
         // Route indices are per plan: depths restart from the snapshot, held values from silence.
         const auto& routes = graph.processPlan.paramRoutes;
         mRouteDepthsLive = routes.size() <= mRouteDepth.size() && routes.size() <= mRouteHeld.size();
         if (mRouteDepthsLive)
         {
            for (size_t r = 0; r < routes.size(); ++r)
            {
               mRouteDepth[r] = routes[r].depth;
               mRouteHeld[r] = 0.0f;
            }
         }
         mLiveParamsValid = graph.paramArena.size() <= mLiveParams.capacity();
         mScenesReady = false;
         if (!mLiveParamsValid)
            return; // not prepared for this arena: read the snapshot, ignore changes until it is
         mLiveParams.assign(graph.paramArena.begin(), graph.paramArena.end());
         adoptScenes(graph, true);
         mAdoptCount.fetch_add(1, std::memory_order_relaxed);

         // Changes drained before this snapshot arrived but made after it was built.
         const int count = mRecentParamCount;
         const int first = (mRecentParamNext - count + kRecentParamCapacity) % kRecentParamCapacity;
         for (int i = 0; i < count; ++i)
         {
            const ParamChange& change = mScratch->recentParams[static_cast<size_t>((first + i) % kRecentParamCapacity)];
            if (seqAfter(change.seq, mAdoptedParamSeq))
               applyParamChange(graph, change, false);
         }
      }

      bool AudioGraphEngine::adoptNoteClips(const AudioGraphSnapshot& graph)
      {
         if (!mLiveParamsValid || graph.topology == 0 || graph.topology != mAdoptedTopology ||
             graph.paramArena.size() != mLiveParams.size())
            return false;
         // The live params stay: they hold the queued changes, and glides under way go on.
         auto& registry = WasmModuleAdapterRegistry::instance();
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         for (const GraphNoteClip& entry : graph.noteClips)
         {
            if (entry.moduleId < 0 || static_cast<size_t>(entry.moduleId) >= byModule.size() ||
                byModule[static_cast<size_t>(entry.moduleId)] < 0)
               continue;
            const AudioGraphNode& node = graph.nodes[static_cast<size_t>(byModule[static_cast<size_t>(entry.moduleId)])];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            void* params = writableLiveParamsFor(graph, node);
            const NoteClip** slot = adapter && params ? adapter->clipSlot(params) : nullptr;
            if (slot)
               *slot = entry.clip.get();
         }
         mAdoptedGraph = &graph;
         mAdoptedGeneration = graph.generation;
         return true;
      }

      void AudioGraphEngine::drainParamQueue(const AudioGraphSnapshot& graph)
      {
         auto& scratch = *mScratch;
         while (true)
         {
            const uint32_t read = mParamReadIndex.load(std::memory_order_relaxed);
            if (read == mParamWriteIndex.load(std::memory_order_acquire))
               break;
            const ParamChange change = scratch.paramQueue[read];
            mParamReadIndex.store((read + 1) % kParamQueueCapacity, std::memory_order_release);

            if (mAdoptedGeneration != 0 && !seqAfter(change.seq, mAdoptedParamSeq))
            {
               mParamChangesStale.fetch_add(1, std::memory_order_relaxed);
               // The snapshot already has the slot's values, but not the recall itself.
               if (change.paramId == kSceneRecallParam && change.moduleId >= 0)
                  applySceneRecall(graph, change, true, true);
               continue;
            }
            scratch.recentParams[static_cast<size_t>(mRecentParamNext)] = change;
            mRecentParamNext = (mRecentParamNext + 1) % kRecentParamCapacity;
            mRecentParamCount = std::min(mRecentParamCount + 1, kRecentParamCapacity);
            applyParamChange(graph, change, true);
         }
      }

      void AudioGraphEngine::applyParamChange(const AudioGraphSnapshot& graph, const ParamChange& change, bool smooth)
      {
         if (change.moduleId == kGlobalParamModule)
         {
            if (change.paramId == static_cast<ParamId>(GlobalParam::TransportPlaying))
               mLivePlaying = change.value >= 0.5f;
            else if (change.paramId == static_cast<ParamId>(GlobalParam::TransportBpm) && change.value > 0.0f)
               mLiveBpm = change.value;
            mParamChangesApplied.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         if (change.paramId == kSceneRecallParam)
         {
            applySceneRecall(graph, change, smooth, false);
            mParamChangesApplied.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         if (change.moduleId < 0 || static_cast<size_t>(change.moduleId) >= byModule.size())
            return;
         const int nodeIndex = byModule[static_cast<size_t>(change.moduleId)];
         if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= graph.nodes.size())
            return;
         if (change.paramId >= kModDepthParamBase)
         {
            // A modulation cable's depth: the ordinal among the cables onto this module's controls.
            const PlanRange routes = graph.processPlan.paramRoutesOfNode(nodeIndex);
            const uint32_t ordinal = static_cast<uint32_t>(change.paramId - kModDepthParamBase);
            if (!mRouteDepthsLive || ordinal >= routes.count || !std::isfinite(change.value))
               return;
            mRouteDepth[routes.begin + ordinal] = clampFloat(change.value, -1.0f, 1.0f);
            mParamChangesApplied.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         const AudioGraphNode& node = graph.nodes[static_cast<size_t>(nodeIndex)];
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
         void* params = writableLiveParamsFor(graph, node);
         if (!adapter || !params)
            return;
         const ParamTable table = adapter->paramTable();
         if (change.paramId >= table.size())
            return;
         const ParamDescriptor& param = table[change.paramId];
         if (!param.isAudio() || param.offset + sizeof(float) > node.paramSize)
            return;
         mParamChangesApplied.fetch_add(1, std::memory_order_relaxed);
         if (mScenesReady && applySceneParamChange(change, change.value, smooth))
            return;

         if (smooth && param.kind == ParamKind::Float && param.smoothingMs > 0.0f)
         {
            float target = change.value;
            if ((param.flags & kParamClamp) != 0)
               target = clampFloat(target, param.minValue, param.maxValue);
            const uint32_t liveOffset = node.paramOffset + param.offset;
            ParamSmoother* freeSmoother = nullptr;
            for (auto& smoother : mScratch->smoothers)
            {
               if (smoother.active && smoother.liveOffset == liveOffset)
               {
                  smoother.target = target;
                  return;
               }
               if (!smoother.active && !freeSmoother)
                  freeSmoother = &smoother;
            }
            if (freeSmoother)
            {
               freeSmoother->liveOffset = liveOffset;
               freeSmoother->nodeIndex = nodeIndex;
               freeSmoother->current = readParam(params, param);
               freeSmoother->target = target;
               freeSmoother->smoothingMs = param.smoothingMs;
               freeSmoother->active = true;
               return;
            }
            // No smoother free: jump.
         }
         writeParam(params, param, change.value);
         adapter->finalizeParams(params);
      }

      void AudioGraphEngine::advanceSmoothers(const AudioGraphSnapshot& graph, int numSamples, float sampleRate)
      {
         mPieceRampCount = 0;
         if (!mLiveParamsValid)
            return;
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& smoother : mScratch->smoothers)
         {
            if (!smoother.active)
               continue;
            if (smoother.nodeIndex < 0 || static_cast<size_t>(smoother.nodeIndex) >= graph.nodes.size() ||
                smoother.liveOffset + sizeof(float) > mLiveParams.size())
            {
               smoother.active = false;
               continue;
            }
            const float blockMs = 1000.0f * static_cast<float>(numSamples) / sampleRate;
            const float coeff = 1.0f - std::exp(-blockMs / smoother.smoothingMs);
            const float from = smoother.current;
            smoother.current += (smoother.target - smoother.current) * coeff;
            const float span = std::max(std::fabs(smoother.target), 1.0f);
            if (std::fabs(smoother.target - smoother.current) <= span * 1.0e-4f)
            {
               smoother.current = smoother.target;
               smoother.active = false;
            }
            std::memcpy(mLiveParams.data() + smoother.liveOffset, &smoother.current, sizeof(float));
            const AudioGraphNode& node = graph.nodes[static_cast<size_t>(smoother.nodeIndex)];
            if (smoother.liveOffset >= node.paramOffset && static_cast<size_t>(mPieceRampCount) < mScratch->pieceRamps.size())
            {
               mScratch->pieceRamps[static_cast<size_t>(mPieceRampCount++)] = {
                  smoother.nodeIndex, smoother.liveOffset - node.paramOffset, from, smoother.current
               };
            }
            if (const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex))
               adapter->finalizeParams(mLiveParams.data() + node.paramOffset);
         }
      }

      void AudioGraphEngine::settleSmoothers(const AudioGraphSnapshot& graph)
      {
         for (auto& smoother : mScratch->smoothers)
         {
            if (!smoother.active)
               continue;
            smoother.active = false;
            if (!mLiveParamsValid || smoother.nodeIndex < 0 || static_cast<size_t>(smoother.nodeIndex) >= graph.nodes.size() ||
                smoother.liveOffset + sizeof(float) > mLiveParams.size())
               continue;
            std::memcpy(mLiveParams.data() + smoother.liveOffset, &smoother.target, sizeof(float));
            const AudioGraphNode& node = graph.nodes[static_cast<size_t>(smoother.nodeIndex)];
            if (const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex))
               adapter->finalizeParams(mLiveParams.data() + node.paramOffset);
         }
      }

   } // namespace wasm
} // namespace bespoke
