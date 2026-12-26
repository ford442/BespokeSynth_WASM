/**
 * BespokeSynth WASM - Audio graph processor: signal taps for the cables on screen
 *
 * setSignalWatches names the outputs to watch and prepareRuntimeStates ties each to its node;
 * the steps and emitters then write what they produced into the bus. Nothing here allocates
 * or locks on the audio thread, and nothing reads the taps back into the graph, so a watched
 * patch renders the same samples as an unwatched one. See SignalTaps.h.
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
      namespace
      {
         /** The type of output `port`, and its ordinal among the adapter's outputs of that type. */
         bool describeOutput(const WasmModuleAdapter& adapter, int port, PortType& type, int& ordinal, int& sameType)
         {
            const auto outputs = adapter.outputPorts();
            if (port < 0 || static_cast<size_t>(port) >= outputs.size())
               return false;
            type = outputs[static_cast<size_t>(port)].type;
            ordinal = 0;
            sameType = 0;
            for (int i = 0; i < static_cast<int>(outputs.size()); ++i)
            {
               if (outputs[static_cast<size_t>(i)].type != type)
                  continue;
               if (i < port)
                  ++ordinal;
               ++sameType;
            }
            return true;
         }
      }

      int AudioGraphEngine::setSignalWatches(const SignalWatch* watches, int count)
      {
         int kept = 0;
         SignalWatch list[kMaxSignalTaps];
         for (int i = 0; watches && i < count && kept < kMaxSignalTaps; ++i)
         {
            const SignalWatch watch = watches[i];
            bool duplicate = watch.moduleId < 0;
            for (int k = 0; k < kept && !duplicate; ++k)
               duplicate = list[k].moduleId == watch.moduleId && list[k].port == watch.port;
            if (!duplicate)
               list[kept++] = watch;
         }
         if (kept == 0 && !mSignalBus)
            return 0;
         if (!mSignalBus)
         {
            // Allocated by the first watch, outside the audio callback's RT scope (as setStemTaps).
            mSignalBus = std::make_unique<SignalTapBus>();
            mSignalScratch = std::make_unique<SignalTapBus>();
         }
         SignalTapBus& bus = *mSignalBus;

         // An output that stays watched keeps its history, wherever it lands in the new order.
         SignalTap* kept64 = mSignalScratch->taps;
         const uint32_t before = bus.count;
         bool unchanged = before == static_cast<uint32_t>(kept);
         for (int i = 0; i < kept && unchanged; ++i)
            unchanged = bus.taps[i].moduleId == list[i].moduleId && bus.taps[i].port == list[i].port;
         if (!unchanged)
         {
            for (int i = 0; i < kept; ++i)
            {
               resetSignalTap(kept64[i], list[i].moduleId, list[i].port, SignalTapKind::None);
               for (uint32_t old = 0; old < before; ++old)
               {
                  if (bus.taps[old].moduleId == list[i].moduleId && bus.taps[old].port == list[i].port)
                  {
                     kept64[i] = bus.taps[old];
                     break;
                  }
               }
            }
            for (int i = 0; i < kMaxSignalTaps; ++i)
            {
               if (i < kept)
                  bus.taps[i] = kept64[i];
               else if (static_cast<uint32_t>(i) < before)
                  resetSignalTap(bus.taps[i], -1, 0, SignalTapKind::None);
            }
            bus.count = static_cast<uint32_t>(kept);
         }
         resolveSignalTaps();
         return kept;
      }

      void AudioGraphEngine::resolveSignalTaps()
      {
         for (NodeRuntime& runtime : mNodeRuntime)
            runtime.signalHead = -1;
         if (!mSignalBus)
            return;
         SignalTapBus& bus = *mSignalBus;
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (int slot = static_cast<int>(bus.count) - 1; slot >= 0; --slot)
         {
            SignalTap& tap = bus.taps[slot];
            mSignalNext[slot] = -1;
            mSignalOrdinal[slot] = 0;
            SignalTapKind kind = SignalTapKind::None;
            for (NodeRuntime& runtime : mNodeRuntime)
            {
               if (runtime.moduleId != tap.moduleId)
                  continue;
               const WasmModuleAdapter* adapter = registry.adapterAt(runtime.typeIndex);
               PortType type = PortType::Audio;
               int ordinal = 0;
               int sameType = 0;
               if (!adapter || !describeOutput(*adapter, tap.port, type, ordinal, sameType))
                  break;
               switch (type)
               {
                  case PortType::Audio:
                     kind = SignalTapKind::Audio;
                     mSignalOrdinal[slot] = static_cast<int16_t>(ordinal);
                     break;
                  case PortType::Modulation:
                     kind = SignalTapKind::Modulation;
                     break;
                  case PortType::Note:
                     kind = SignalTapKind::Note;
                     // As the plan's notePortFilters: one Note output takes every event.
                     mSignalOrdinal[slot] = static_cast<int16_t>(sameType > 1 ? ordinal : -1);
                     break;
                  case PortType::Pulse:
                     kind = SignalTapKind::Pulse;
                     break;
                  default:
                     break;
               }
               if (kind != SignalTapKind::None)
               {
                  mSignalNext[slot] = static_cast<int16_t>(runtime.signalHead);
                  runtime.signalHead = slot;
               }
               break;
            }
            // A slot whose output changed kind (another module took the id) starts over.
            if (tap.kind != static_cast<uint8_t>(kind))
               resetSignalTap(tap, tap.moduleId, tap.port, kind);
         }
      }

      int AudioGraphEngine::signalHeadOf(int nodeIndex, int moduleId) const
      {
         if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= mNodeRuntime.size())
            return -1;
         const NodeRuntime& runtime = mNodeRuntime[static_cast<size_t>(nodeIndex)];
         // A snapshot other than the prepared one draws nothing until it is prepared.
         return runtime.moduleId == moduleId ? runtime.signalHead : -1;
      }

      void AudioGraphEngine::captureSignal(int nodeIndex,
                                           int moduleId,
                                           SignalTapKind kind,
                                           int ordinal,
                                           const float* left,
                                           const float* right,
                                           int numSamples)
      {
         if (!left)
            return;
         for (int slot = signalHeadOf(nodeIndex, moduleId); slot >= 0; slot = mSignalNext[slot])
         {
            SignalTap& tap = mSignalBus->taps[slot];
            if (tap.kind == static_cast<uint8_t>(kind) && mSignalOrdinal[slot] == ordinal)
               writeSignalTap(tap, left, right, numSamples);
         }
      }

      void AudioGraphEngine::captureSignalNotes(int nodeIndex, int moduleId, const WasmNoteEvent* notes, int count)
      {
         for (int slot = signalHeadOf(nodeIndex, moduleId); slot >= 0; slot = mSignalNext[slot])
         {
            SignalTap& tap = mSignalBus->taps[slot];
            if (tap.kind != static_cast<uint8_t>(SignalTapKind::Note))
               continue;
            const int filter = mSignalOrdinal[slot];
            for (int i = 0; i < count; ++i)
            {
               const WasmNoteEvent& note = notes[i];
               if (note.kind != NoteEventKind::Note || !note.isNoteOn || note.velocity <= 0.0f)
                  continue;
               if (filter >= 0 && note.outputPort != filter)
                  continue;
               writeSignalTapEvent(tap, note.pitch, note.velocity);
            }
         }
      }

      void AudioGraphEngine::captureSignalPulses(int nodeIndex, int moduleId, int count)
      {
         for (int slot = signalHeadOf(nodeIndex, moduleId); slot >= 0; slot = mSignalNext[slot])
         {
            SignalTap& tap = mSignalBus->taps[slot];
            if (tap.kind != static_cast<uint8_t>(SignalTapKind::Pulse))
               continue;
            for (int i = 0; i < count; ++i)
               writeSignalTapEvent(tap, 0, 1.0f);
         }
      }

      void AudioGraphEngine::captureSignalPhase(int nodeIndex, int moduleId, float phase)
      {
         for (int slot = signalHeadOf(nodeIndex, moduleId); slot >= 0; slot = mSignalNext[slot])
            mSignalBus->taps[slot].phase = phase;
      }

      void AudioGraphEngine::clearSignalTaps()
      {
         if (!mSignalBus)
            return;
         for (uint32_t slot = 0; slot < mSignalBus->count; ++slot)
            clearSignalTap(mSignalBus->taps[slot]);
      }
   } // namespace wasm
} // namespace bespoke
