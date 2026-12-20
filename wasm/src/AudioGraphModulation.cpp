/**
 * BespokeSynth WASM - Audio graph processor: per-parameter modulation
 *
 * A modulation cable onto a control (PlanParamRoute) adds depth * signal to it each piece. Every
 * control follows at block rate: the node runs with a copy of its Params where the modulated
 * values are written at the piece's first sample. A kParamAudioRate control of a step also gets
 * the value per sample (WasmAudioProcessContext::paramSignals). Event emitters run before every
 * step, so their cables read the value their source held at the end of the previous piece.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <algorithm>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      namespace
      {
         /** The route's signal mapped to its polarity: signal * scale + offset. */
         void routeMapping(const PlanParamRoute& route, float& scale, float& offset)
         {
            const bool bipolar = (route.flags & kPlanRouteBipolar) != 0;
            const bool sourceUnipolar = (route.flags & kPlanRouteSourceUnipolar) != 0;
            scale = 1.0f;
            offset = 0.0f;
            if (bipolar && sourceUnipolar)
            {
               scale = 2.0f; // 0..1 -> -1..1
               offset = -1.0f;
            }
            else if (!bipolar && !sourceUnipolar)
            {
               scale = 0.5f; // -1..1 -> 0..1
               offset = 0.5f;
            }
         }
      }

      float AudioGraphEngine::routeDepth(const AudioProcessPlan& plan, uint32_t routeIndex) const
      {
         if (mRouteDepthsLive && routeIndex < mRouteDepth.size())
            return mRouteDepth[routeIndex];
         return plan.paramRoutes[routeIndex].depth;
      }

      float AudioGraphEngine::signalSample(PlanSignal signal, int index, int numSamples)
      {
         if (!signal.valid() || index < 0 || index >= numSamples)
            return 0.0f;
         if (!signal.audio)
         {
            const float* mod = modulationSlotBuffer(signal.slot, numSamples);
            return mod ? mod[index] : 0.0f;
         }
         const float* left = audioSlotBuffer(signal.slot, 0, numSamples);
         if (!left)
            return 0.0f;
         if (audioSlotChannels(signal.slot) < 2)
            return left[index];
         const float* right = audioSlotBuffer(signal.slot, 1, numSamples);
         return right ? (left[index] + right[index]) * 0.5f : left[index];
      }

      void AudioGraphEngine::accumulateSignal(float* dst, PlanSignal signal, float scale, float offset, int numSamples)
      {
         if (!dst || !signal.valid())
            return;
         if (!signal.audio)
         {
            if (const float* mod = modulationSlotBuffer(signal.slot, numSamples))
            {
               for (int i = 0; i < numSamples; ++i)
                  dst[i] += mod[i] * scale + offset;
            }
            return;
         }
         const float* left = audioSlotBuffer(signal.slot, 0, numSamples);
         if (!left)
            return;
         const float* right = audioSlotChannels(signal.slot) == 2 ? audioSlotBuffer(signal.slot, 1, numSamples) : nullptr;
         if (!right)
         {
            for (int i = 0; i < numSamples; ++i)
               dst[i] += left[i] * scale + offset;
            return;
         }
         const float half = scale * 0.5f;
         for (int i = 0; i < numSamples; ++i)
            dst[i] += (left[i] + right[i]) * half + offset;
      }

      const void* AudioGraphEngine::paramsForPiece(const Piece& piece,
                                                   int nodeIndex,
                                                   const AudioGraphNode& node,
                                                   const WasmModuleAdapter& adapter,
                                                   WasmAudioProcessContext* context)
      {
         const void* live = liveParamsFor(piece.graph, node);
         const AudioProcessPlan& plan = piece.plan;
         const PlanRange routes = plan.paramRoutesOfNode(nodeIndex);
         // Unprepared for this plan (no allocation here): the node runs unmodulated.
         if (!live || routes.empty() || node.paramSize > mModulatedParams.size() ||
             routes.begin + routes.count > mRouteHeld.size())
            return live;

         const ParamTable table = adapter.paramTable();
         const int numSamples = piece.numSamples;
         const size_t block = static_cast<size_t>(mPreparedBlockSize);
         const int signalCapacity = block > 0 ? static_cast<int>(mParamSignalArena.size() / block) : 0;
         uint8_t* params = mModulatedParams.data();
         bool copied = false;
         int signalCount = 0;
         const uint32_t end = routes.begin + routes.count;

         for (uint32_t i = routes.begin; i < end; ++i)
         {
            const PlanParamRoute& first = plan.paramRoutes[i];
            if (!first.source.valid() || first.paramId >= table.size())
               continue;
            // Each control once, at its first cable; the later cables onto it are summed there.
            bool seen = false;
            for (uint32_t j = routes.begin; j < i && !seen; ++j)
               seen = plan.paramRoutes[j].paramId == first.paramId && plan.paramRoutes[j].source.valid();
            if (seen)
               continue;
            if (!copied)
            {
               std::memcpy(params, live, node.paramSize);
               copied = true;
            }
            const ParamDescriptor& param = table[first.paramId];
            const float base = readParam(live, param);

            const bool audioRate = context && (first.flags & kPlanRouteAudioRate) != 0 && signalCount < signalCapacity &&
                                   first.paramId < mParamSignalPtrs.size();
            if (audioRate)
            {
               float* signal = mParamSignalArena.data() + static_cast<size_t>(signalCount++) * block;
               std::fill(signal, signal + numSamples, 0.0f);
               for (uint32_t j = i; j < end; ++j)
               {
                  const PlanParamRoute& route = plan.paramRoutes[j];
                  if (route.paramId != first.paramId || !route.source.valid())
                     continue;
                  float scale = 1.0f;
                  float offset = 0.0f;
                  routeMapping(route, scale, offset);
                  const float depth = routeDepth(plan, j);
                  accumulateSignal(signal, route.source, scale * depth, offset * depth, numSamples);
               }
               for (int k = 0; k < numSamples; ++k)
                  signal[k] = modulateParamValue(param, base, signal[k]);
               mParamSignalPtrs[first.paramId] = signal;
               writeParam(params, param, signal[0]);
               continue;
            }

            float amount = 0.0f;
            for (uint32_t j = i; j < end; ++j)
            {
               const PlanParamRoute& route = plan.paramRoutes[j];
               if (route.paramId != first.paramId || !route.source.valid())
                  continue;
               float scale = 1.0f;
               float offset = 0.0f;
               routeMapping(route, scale, offset);
               const float raw =
               (route.flags & kPlanRouteHeld) != 0 ? mRouteHeld[j] : signalSample(route.source, 0, numSamples);
               amount += routeDepth(plan, j) * (raw * scale + offset);
            }
            writeParam(params, param, modulateParamValue(param, base, amount));
         }

         if (!copied)
            return live;
         adapter.finalizeParams(params);
         if (context && signalCount > 0)
         {
            context->paramSignals = mParamSignalPtrs.data();
            context->paramSignalCount = static_cast<int>(mParamSignalPtrs.size());
         }
         return params;
      }

      void AudioGraphEngine::clearParamSignals(const Piece& piece, int nodeIndex)
      {
         const PlanRange routes = piece.plan.paramRoutesOfNode(nodeIndex);
         for (uint32_t i = routes.begin; i < routes.begin + routes.count; ++i)
         {
            const ParamId id = piece.plan.paramRoutes[i].paramId;
            if (id < mParamSignalPtrs.size())
               mParamSignalPtrs[id] = nullptr;
         }
      }

      void AudioGraphEngine::sampleHeldRoutes(const Piece& piece, const PlanStep& step)
      {
         for (int r : piece.plan.heldRoutesOf(step))
         {
            if (r < 0 || static_cast<size_t>(r) >= mRouteHeld.size() ||
                static_cast<size_t>(r) >= piece.plan.paramRoutes.size())
               continue;
            mRouteHeld[static_cast<size_t>(r)] =
            signalSample(piece.plan.paramRoutes[static_cast<size_t>(r)].source, piece.numSamples - 1, piece.numSamples);
         }
      }

   } // namespace wasm
} // namespace bespoke
