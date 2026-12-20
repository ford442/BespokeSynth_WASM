/**
 * BespokeSynth WASM - Audio graph processor: lifecycle and runtime state
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <algorithm>
#include <memory>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      AudioGraphEngine::AudioGraphEngine()
      : mScratch(std::make_unique<ProcessScratch>())
      {
      }

      AudioGraphEngine::~AudioGraphEngine()
      {
         for (auto& slot : mRuntimeSlots)
            destroySlot(slot);
      }

      void AudioGraphEngine::prepareForBlock(int maxBlockSize, int maxAudioSlots, int maxModulationSlots)
      {
         maxBlockSize = std::max(1, std::min(maxBlockSize, kMaxBlockSize));
         maxAudioSlots = std::max(1, maxAudioSlots);
         maxModulationSlots = std::max(0, maxModulationSlots);

         mPreparedBlockSize = maxBlockSize;
         mPreparedAudioSlots = maxAudioSlots;
         mPreparedModulationSlots = maxModulationSlots;

         const size_t audioSamples = static_cast<size_t>(maxAudioSlots) * 2u * static_cast<size_t>(maxBlockSize);
         if (mAudioArena.size() < audioSamples)
            mAudioArena.resize(audioSamples);
         if (mSlotChannels.size() < static_cast<size_t>(maxAudioSlots))
            mSlotChannels.resize(static_cast<size_t>(maxAudioSlots), 1);

         const size_t modSamples = static_cast<size_t>(maxModulationSlots) * static_cast<size_t>(maxBlockSize);
         if (mModulationArena.size() < modSamples)
            mModulationArena.resize(modSamples);

         if (mSummedModulation.size() < static_cast<size_t>(maxBlockSize))
            mSummedModulation.resize(static_cast<size_t>(maxBlockSize));
         if (mInputScratch.size() < static_cast<size_t>(maxBlockSize))
            mInputScratch.resize(static_cast<size_t>(maxBlockSize));
      }

      void AudioGraphEngine::resetClock()
      {
         mAudioTimeSeconds = 0.0;
         mBeatPosition = 0.0;
         mPublishedBeat.store(0.0, std::memory_order_relaxed);
         mNoteWriteIndex.store(0, std::memory_order_relaxed);
         mNoteReadIndex.store(0, std::memory_order_relaxed);
         mPendingCount = 0;
         mBlockNoteCount = 0;
         // The MIDI-out ring is not cleared: it carries the note-offs for whatever is still sounding
         // on the external port, which the host drains after the reset.
         flushMidiOutHeld();
         mScratch->midiOutHeld.fill(0);
         mScratch->stoppedTouched.fill(0);
         mScratch->stoppedHeld.fill(0);
         mStoppedTouchedCount = 0;
         mTransportWasPlaying = false;
         mMidiNoteCount = 0;
         for (auto& slot : mRuntimeSlots)
            destroySlot(slot);
         mRuntimeSlots.clear();
         mSlotIndexByModuleId.clear();
         mRuntimeArena.clear();
         mNodeRuntime.clear();
         // The next block re-adopts its snapshot; queued changes stay (they are newer than it).
         mAdoptedGraph = nullptr;
         mLiveParamsValid = false;
         mRecentParamCount = 0;
         for (auto& smoother : mScratch->smoothers)
            smoother.active = false;
      }

      void AudioGraphEngine::prepareRuntimeStates(const AudioGraphSnapshot& graph)
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& slot : mRuntimeSlots)
         {
            if (slot.size == 0 || slot.dormant)
               continue;
            const bool present = std::any_of(graph.nodes.begin(), graph.nodes.end(),
                                             [&slot](const AudioGraphNode& node)
                                             {
                                                return node.id == slot.moduleId && node.typeIndex == slot.typeIndex;
                                             });
            if (present)
               continue;
            // Keep the arena bytes so an undo that restores this id reuses them.
            const WasmModuleAdapter* adapter = registry.adapterAt(slot.typeIndex);
            if (adapter && slot.offset + slot.size <= mRuntimeArena.size())
            {
               adapter->destroyRuntimeState(mRuntimeArena.data() + slot.offset);
               adapter->initRuntimeState(mRuntimeArena.data() + slot.offset);
            }
            slot.dormant = true;
         }

         mNodeRuntime.assign(graph.nodes.size(), NodeRuntime{});
         for (size_t i = 0; i < graph.nodes.size(); ++i)
         {
            const auto& node = graph.nodes[i];
            stateFor(node);
            NodeRuntime& runtime = mNodeRuntime[i];
            runtime.moduleId = node.id;
            runtime.typeIndex = node.typeIndex;
            auto it = mSlotIndexByModuleId.find(node.id);
            if (it != mSlotIndexByModuleId.end())
            {
               RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(it->second)];
               slot.dormant = false;
               if (slot.size > 0 && slot.typeIndex == node.typeIndex)
                  runtime.slotIndex = it->second;
            }
         }

         const AudioProcessPlan& plan = graph.processPlan;
         const size_t perSource = static_cast<size_t>(kMaxNoteEventsPerBlock);
         growTo(mNoteSourceScratch, plan.noteSourcePlans.size() * perSource);
         growTo(mNoteSourceCounts, plan.noteSourcePlans.size());
         growTo(mPulseSourceScratch, plan.pulseSourceNodeIndices.size() * perSource);
         growTo(mPulseSourceCounts, plan.pulseSourceNodeIndices.size());
         growTo(mAudioInputScratch, static_cast<size_t>(plan.maxAudioFanIn));
         growTo(mDownmixScratch, static_cast<size_t>(plan.maxAudioFanIn) * static_cast<size_t>(mPreparedBlockSize));
         growTo(mRouteDepth, plan.paramRoutes.size());
         growTo(mRouteHeld, plan.paramRoutes.size());
         // Signals per audio-rate control: from its cables, or the ramp of its smoother (any node).
         size_t maxTable = static_cast<size_t>(plan.maxModulatedParams);
         size_t maxAudioRate = static_cast<size_t>(plan.maxAudioRateParams);
         for (const auto& node : graph.nodes)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (!adapter)
               continue;
            const ParamTable table = adapter->paramTable();
            const size_t audioRate = static_cast<size_t>(std::count_if(table.begin(), table.end(),
                                                                       [](const ParamDescriptor& param)
                                                                       {
                                                                          return (param.flags & kParamAudioRate) != 0;
                                                                       }));
            if (audioRate > 0)
               maxTable = std::max(maxTable, table.size());
            maxAudioRate = std::max(maxAudioRate, audioRate);
         }
         growTo(mParamSignalPtrs, maxTable);
         growTo(mParamSignalArena, maxAudioRate * static_cast<size_t>(mPreparedBlockSize));
         growTo(mFeedbackRing, plan.feedbackLines.size() * 2u * static_cast<size_t>(kFeedbackDelayFrames));
         growTo(mFeedbackChannels, plan.feedbackLines.size());
         growTo(mCompensationArena, static_cast<size_t>(plan.compensationFrames) * 2u);
         growTo(mCompensationOffset, plan.audioInputDelays.size());
         growTo(mCompensationPos, plan.audioInputDelays.size());
         growTo(mCompensationScratch, static_cast<size_t>(plan.maxAudioFanIn) * 2u * static_cast<size_t>(mPreparedBlockSize));
         uint32_t maxParamSize = 0;
         for (const auto& node : graph.nodes)
            maxParamSize = std::max(maxParamSize, node.paramSize);
         growTo(mModulatedParams, static_cast<size_t>(maxParamSize));
         // Adoption copies the arena with assign(), which then stays within capacity.
         if (mLiveParams.capacity() < graph.paramArena.size())
            mLiveParams.reserve(graph.paramArena.size() * 2);
         mPrepareCount.fetch_add(1, std::memory_order_relaxed);
      }

      bool AudioGraphEngine::preparedState(int nodeIndex, const AudioGraphNode& node, void*& state)
      {
         state = nullptr;
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
         if (!adapter || adapter->runtimeStateSize() == 0)
            return true;
         int slotIndex = -1;
         if (nodeIndex >= 0 && static_cast<size_t>(nodeIndex) < mNodeRuntime.size())
         {
            const NodeRuntime& runtime = mNodeRuntime[static_cast<size_t>(nodeIndex)];
            if (runtime.moduleId == node.id && runtime.typeIndex == node.typeIndex)
               slotIndex = runtime.slotIndex;
         }
         if (slotIndex < 0)
         {
            // A snapshot other than the prepared one (same modules, other order): find() does not allocate.
            auto it = mSlotIndexByModuleId.find(node.id);
            if (it != mSlotIndexByModuleId.end())
               slotIndex = it->second;
         }
         if (slotIndex < 0)
            return false;
         const RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(slotIndex)];
         if (slot.typeIndex != node.typeIndex || slot.size != adapter->runtimeStateSize() ||
             slot.offset + slot.size > mRuntimeArena.size())
            return false;
         state = mRuntimeArena.data() + slot.offset;
         return true;
      }

      AudioGraphEngine::Stats AudioGraphEngine::stats() const
      {
         Stats stats;
         stats.prepareCount = mPrepareCount.load(std::memory_order_relaxed);
         stats.adoptCount = mAdoptCount.load(std::memory_order_relaxed);
         stats.paramChangesApplied = mParamChangesApplied.load(std::memory_order_relaxed);
         stats.paramChangesDropped = mParamChangesDropped.load(std::memory_order_relaxed);
         stats.paramChangesStale = mParamChangesStale.load(std::memory_order_relaxed);
         stats.skippedNodes = mSkippedNodes.load(std::memory_order_relaxed);
         stats.timedNotes = mTimedNotes.load(std::memory_order_relaxed);
         stats.lateNotes = mLateNotes.load(std::memory_order_relaxed);
         stats.splitBlocks = mSplitBlocks.load(std::memory_order_relaxed);
         return stats;
      }

      void AudioGraphEngine::destroySlot(RuntimeSlot& slot)
      {
         if (slot.size == 0)
            return;
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(slot.typeIndex);
         if (adapter && slot.offset + slot.size <= mRuntimeArena.size())
            adapter->destroyRuntimeState(mRuntimeArena.data() + slot.offset);
         slot.size = 0;
      }

      void* AudioGraphEngine::stateFor(const AudioGraphNode& node)
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
         if (!adapter)
            return nullptr;

         const size_t needed = adapter->runtimeStateSize();
         if (needed == 0)
            return nullptr;

         auto it = mSlotIndexByModuleId.find(node.id);
         if (it != mSlotIndexByModuleId.end())
         {
            RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(it->second)];
            if (slot.typeIndex == node.typeIndex && slot.size == needed)
               return mRuntimeArena.data() + slot.offset;
            destroySlot(slot);
         }

         const uint32_t offset = alignAudioGraphOffset(static_cast<uint32_t>(mRuntimeArena.size()), 16);
         mRuntimeArena.resize(static_cast<size_t>(offset) + needed, 0);

         RuntimeSlot slot;
         slot.moduleId = node.id;
         slot.typeIndex = node.typeIndex;
         slot.offset = offset;
         slot.size = static_cast<uint32_t>(needed);
         adapter->initRuntimeState(mRuntimeArena.data() + offset);

         if (it != mSlotIndexByModuleId.end())
         {
            mRuntimeSlots[static_cast<size_t>(it->second)] = slot;
         }
         else
         {
            mSlotIndexByModuleId[node.id] = static_cast<int>(mRuntimeSlots.size());
            mRuntimeSlots.push_back(slot);
         }
         return mRuntimeArena.data() + offset;
      }

      void AudioGraphEngine::resetEventSourceState()
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& slot : mRuntimeSlots)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(slot.typeIndex);
            if (!adapter || slot.size == 0)
               continue;
            const WasmAudioRole role = adapter->audioRole();
            if (role != WasmAudioRole::NoteSource && role != WasmAudioRole::NoteProcessor &&
                role != WasmAudioRole::PulseSource)
               continue;
            adapter->destroyRuntimeState(mRuntimeArena.data() + slot.offset);
            adapter->initRuntimeState(mRuntimeArena.data() + slot.offset);
         }
      }

   } // namespace wasm
} // namespace bespoke
