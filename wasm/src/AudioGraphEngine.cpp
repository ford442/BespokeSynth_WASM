/**
 * BespokeSynth WASM - Audio graph processor: lifecycle and runtime state
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/AudioProcessPlan.h"
#include "AudioGraphEngineInternal.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      namespace
      {
         constexpr std::align_val_t kRuntimeStateAlignment{ 16 };

         /** Zeroed, as the shared arena it replaces was: some states rely on it. */
         uint8_t* allocateRuntimeState(size_t size)
         {
            auto* data = static_cast<uint8_t*>(::operator new(size, kRuntimeStateAlignment, std::nothrow));
            if (data)
               std::memset(data, 0, size);
            return data;
         }

         void freeRuntimeState(uint8_t* data)
         {
            ::operator delete(data, kRuntimeStateAlignment);
         }
      }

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
         mPendingExpressionCount = 0;
         mBlockExpressionCount = 0;
         mStoppedGestureCount = 0;
         // The MIDI-out ring is not cleared: it carries the note-offs for whatever is still sounding
         // on the external port, which the host drains after the reset.
         flushMidiOutHeld();
         mScratch->midiOutHeld.fill(0);
         mMidiOutGestureCount = 0;
         mScratch->stoppedTouched.fill(0);
         mScratch->stoppedHeld.fill(0);
         mStoppedTouchedCount = 0;
         mTransportWasPlaying = false;
         mMidiNoteCount = 0;
         for (auto& slot : mRuntimeSlots)
            destroySlot(slot);
         mRuntimeSlots.clear();
         mFreeSlots.clear();
         mSlotIndexByModuleId.clear();
         mEmitterNotes.clear();
         mNodeRuntime.clear();
         clearTapNotes();
         clearSignalTaps();
         // The next block re-adopts its snapshot; queued changes stay (they are newer than it).
         mAdoptedGraph = nullptr;
         mLiveParamsValid = false;
         forgetScenes();
         mRecentParamCount = 0;
         for (auto& smoother : mScratch->smoothers)
            smoother.active = false;
      }

      void AudioGraphEngine::prepareRuntimeStates(const AudioGraphSnapshot& graph)
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         const uint32_t stamp = ++mPrepareStamp;
         mNodeRuntime.assign(graph.nodes.size(), NodeRuntime{});
         for (size_t i = 0; i < graph.nodes.size(); ++i)
         {
            const auto& node = graph.nodes[i];
            NodeRuntime& runtime = mNodeRuntime[i];
            runtime.moduleId = node.id;
            runtime.typeIndex = node.typeIndex;
            runtime.slotIndex = slotFor(node);
            if (runtime.slotIndex >= 0)
               mRuntimeSlots[static_cast<size_t>(runtime.slotIndex)].stamp = stamp;
         }
         for (const EventSourcePlan& source : graph.processPlan.noteSourcePlans)
         {
            if (source.nodeIndex < 0 || static_cast<size_t>(source.nodeIndex) >= mNodeRuntime.size())
               continue;
            NodeRuntime& runtime = mNodeRuntime[static_cast<size_t>(source.nodeIndex)];
            auto& open = mEmitterNotes[runtime.moduleId];
            if (!open)
               open = std::make_unique<EmitterNotes>();
            open->stamp = stamp;
            runtime.emitterNotes = open.get();
         }
         // Modules that left the graph give their state back; an undo that restores one starts fresh.
         for (size_t i = 0; i < mRuntimeSlots.size(); ++i)
         {
            if (mRuntimeSlots[i].moduleId >= 0 && mRuntimeSlots[i].stamp != stamp)
               releaseSlot(static_cast<int>(i));
         }
         std::erase_if(mEmitterNotes, [stamp](const auto& entry)
                       {
                          return entry.second->stamp != stamp;
                       });
         assignTaps(graph);
         resolveSignalTaps();

         const AudioProcessPlan& plan = graph.processPlan;
         // A patch that outgrew the slots the host asked for (a macro has eight) gets more here.
         if (mPreparedBlockSize > 0 &&
             (plan.bufferSlotCount > mPreparedAudioSlots || plan.modulationSlotCount > mPreparedModulationSlots))
            prepareForBlock(mPreparedBlockSize, std::max(mPreparedAudioSlots, plan.bufferSlotCount + 8),
                            std::max(mPreparedModulationSlots, plan.modulationSlotCount + 8));
         prepareScenes(graph);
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
         if (slot.moduleId != node.id || slot.typeIndex != node.typeIndex || slot.size != adapter->runtimeStateSize() ||
             !slot.data)
            return false;
         state = slot.data;
         return true;
      }

      const void* AudioGraphEngine::runtimeStateOf(int moduleId) const
      {
         auto it = mSlotIndexByModuleId.find(moduleId);
         return it != mSlotIndexByModuleId.end() ? mRuntimeSlots[static_cast<size_t>(it->second)].data : nullptr;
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
         stats.expressionsApplied = mExpressionsApplied.load(std::memory_order_relaxed);
         stats.expressionsDropped = mExpressionsDropped.load(std::memory_order_relaxed);
         stats.runtimeStateBytes = mRuntimeStateBytes;
         stats.runtimeStates = mSlotIndexByModuleId.size();
         return stats;
      }

      void AudioGraphEngine::destroySlot(RuntimeSlot& slot)
      {
         if (slot.data)
         {
            if (const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(slot.typeIndex))
               adapter->destroyRuntimeState(slot.data);
            freeRuntimeState(slot.data);
            mRuntimeStateBytes -= slot.size;
         }
         slot.data = nullptr;
         slot.size = 0;
      }

      void AudioGraphEngine::releaseSlot(int index)
      {
         RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(index)];
         destroySlot(slot);
         mSlotIndexByModuleId.erase(slot.moduleId);
         slot.moduleId = -1;
         slot.typeIndex = -1;
         mFreeSlots.push_back(index);
      }

      int AudioGraphEngine::slotFor(const AudioGraphNode& node)
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
         const size_t needed = adapter ? adapter->runtimeStateSize() : 0;
         if (needed == 0)
            return -1; // a slot left from another type is released as unseen

         auto it = mSlotIndexByModuleId.find(node.id);
         int index = it != mSlotIndexByModuleId.end() ? it->second : -1;
         if (index >= 0)
         {
            RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(index)];
            if (slot.typeIndex == node.typeIndex && slot.size == needed && slot.data)
               return index; // the same allocation as last time: state carries on
            destroySlot(slot); // the type changed under this id: start fresh
         }

         uint8_t* data = allocateRuntimeState(needed);
         if (!data)
         {
            if (index >= 0)
               releaseSlot(index);
            return -1; // processBlock skips the node
         }
         adapter->initRuntimeState(data);
         mRuntimeStateBytes += needed;

         if (index < 0)
         {
            if (!mFreeSlots.empty())
            {
               index = mFreeSlots.back();
               mFreeSlots.pop_back();
            }
            else
            {
               index = static_cast<int>(mRuntimeSlots.size());
               mRuntimeSlots.emplace_back();
            }
            mSlotIndexByModuleId[node.id] = index;
         }
         RuntimeSlot& slot = mRuntimeSlots[static_cast<size_t>(index)];
         slot.moduleId = node.id;
         slot.typeIndex = node.typeIndex;
         slot.size = static_cast<uint32_t>(needed);
         slot.data = data;
         return index;
      }

      void AudioGraphEngine::resetEventSourceState()
      {
         clearTapNotes();
         clearSignalTaps();
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& slot : mRuntimeSlots)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(slot.typeIndex);
            if (!adapter || !slot.data)
               continue;
            const WasmAudioRole role = adapter->audioRole();
            if (role != WasmAudioRole::NoteSource && role != WasmAudioRole::NoteProcessor &&
                role != WasmAudioRole::PulseSource)
               continue;
            adapter->endCapture(slot.data, slot.moduleId, mScratch->clipCapture);
            if (adapter->stopRuntimeState(slot.data))
               continue;
            const auto open = mEmitterNotes.find(slot.moduleId);
            if (open != mEmitterNotes.end())
               open->second->output.orphanAll();
         }
      }

      bool prepareSnapshotForOffline(AudioGraphSnapshot& graph, std::string& error)
      {
         graph.generation = 1; // tracked: morphs move the live params (the engine is new, so any value will do)
         graph.transportPlaying = true;
         if (graph.transportBPM <= 0.0f)
            graph.transportBPM = 120.0f;

         // A looper left on Record or Overdub would clear or change the loop: play what it holds. The
         // same goes for a clip that is recording (Replace would silence it).
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (const auto& node : graph.nodes)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            if (!adapter || static_cast<size_t>(node.paramOffset) + node.paramSize > graph.paramArena.size())
               continue;
            void* params = graph.paramArena.data() + node.paramOffset;
            for (const ParamDescriptor& param : adapter->paramTable())
            {
               if (param.isAudio() && (param.flags & kParamTransient) != 0)
                  writeParam(params, param, param.defaultValue);
            }
            if (std::string_view(adapter->typeId()) != "looper")
               continue;
            const ParamDescriptor* command = findParam(adapter->paramTable(), "command");
            if (command && (readParam(params, *command) == 1.0f || readParam(params, *command) == 2.0f))
               writeParam(params, *command, 0.0f);
         }

         compileAudioProcessPlan(graph, graph.processPlan);
         if (!graph.processPlan.valid || graph.processPlan.hasCycle)
         {
            error = "Audio graph is not renderable";
            return false;
         }
         return true;
      }

   } // namespace wasm
} // namespace bespoke
