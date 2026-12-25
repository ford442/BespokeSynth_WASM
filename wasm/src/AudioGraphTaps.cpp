/**
 * BespokeSynth WASM - Audio graph processor: module taps for the visualizers
 *
 * prepareRuntimeStates hands each watched node a slot in the TapBus; processBlock writes
 * the node's output or held notes there as its step runs. Nothing here allocates on the
 * audio thread, and nothing reads the taps back into the graph. See ModuleTaps.h.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      void AudioGraphEngine::assignTaps(const AudioGraphSnapshot& graph)
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         auto watched = [&](const AudioGraphNode& node)
         {
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            return adapter && adapter->tapKind() != WasmTapKind::None;
         };

         // Modules that already have a slot keep it (and what it shows).
         bool used[kMaxTaps] = {};
         for (size_t i = 0; i < graph.nodes.size(); ++i)
         {
            const AudioGraphNode& node = graph.nodes[i];
            if (!watched(node))
               continue;
            if (!mTapBus)
               mTapBus = std::make_unique<TapBus>();
            if (const ModuleTap* tap = findTap(*mTapBus, node.id))
            {
               const int slot = static_cast<int>(tap - mTapBus->taps);
               mNodeRuntime[i].tapSlot = slot;
               used[slot] = true;
            }
         }
         if (!mTapBus)
            return;
         for (int slot = 0; slot < kMaxTaps; ++slot)
         {
            if (!used[slot] && mTapBus->taps[slot].moduleId >= 0)
               resetTap(mTapBus->taps[slot], -1);
         }
         int free = 0;
         for (size_t i = 0; i < graph.nodes.size(); ++i)
         {
            const AudioGraphNode& node = graph.nodes[i];
            if (mNodeRuntime[i].tapSlot >= 0 || !watched(node))
               continue;
            while (free < kMaxTaps && mTapBus->taps[free].moduleId >= 0)
               ++free;
            if (free == kMaxTaps)
               break; // more visualizers than slots: the rest stay blank
            resetTap(mTapBus->taps[free], node.id);
            mNodeRuntime[i].tapSlot = free;
         }
      }

      ModuleTap* AudioGraphEngine::tapFor(int nodeIndex, int moduleId)
      {
         if (!mTapBus)
            return nullptr;
         if (nodeIndex >= 0 && static_cast<size_t>(nodeIndex) < mNodeRuntime.size())
         {
            const NodeRuntime& runtime = mNodeRuntime[static_cast<size_t>(nodeIndex)];
            if (runtime.moduleId == moduleId)
               return runtime.tapSlot >= 0 ? &mTapBus->taps[runtime.tapSlot] : nullptr;
         }
         // A snapshot other than the prepared one (same modules, other order).
         const ModuleTap* tap = findTap(*mTapBus, moduleId);
         return tap ? &mTapBus->taps[tap - mTapBus->taps] : nullptr;
      }

      void AudioGraphEngine::captureNoteTap(int nodeIndex, int moduleId, const WasmNoteEvent* notes, int count)
      {
         ModuleTap* tap = tapFor(nodeIndex, moduleId);
         if (!tap)
            return;
         for (int i = 0; i < count; ++i)
         {
            if (notes[i].kind == NoteEventKind::Note)
               writeTapNote(*tap, notes[i].pitch, notes[i].velocity, notes[i].isNoteOn);
         }
      }

      void AudioGraphEngine::clearTapNotes()
      {
         if (!mTapBus)
            return;
         for (ModuleTap& tap : mTapBus->taps)
            std::memset(tap.data, 0, sizeof(tap.data));
      }
   } // namespace wasm
} // namespace bespoke
