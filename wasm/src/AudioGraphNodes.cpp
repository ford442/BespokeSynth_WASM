/**
 * BespokeSynth WASM - Audio graph processor: node execution (one piece of a block)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include "BespokeWasm/DspSimd.h"
#include "BespokeWasm/InputAudioBus.h"
#include <algorithm>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      float* AudioGraphEngine::audioSlotBuffer(int slot, int channel, int numSamples)
      {
         if (slot < 0 || slot >= mPreparedAudioSlots || numSamples > mPreparedBlockSize || channel < 0 || channel > 1)
            return nullptr;
         const size_t block = static_cast<size_t>(mPreparedBlockSize);
         return mAudioArena.data() + (static_cast<size_t>(slot) * 2u + static_cast<size_t>(channel)) * block;
      }

      int AudioGraphEngine::audioSlotChannels(int slot) const
      {
         if (slot < 0 || static_cast<size_t>(slot) >= mSlotChannels.size())
            return 1;
         return mSlotChannels[static_cast<size_t>(slot)];
      }

      void AudioGraphEngine::publishOutputPeaks(const float* const* channels, int numChannels, int numSamples)
      {
         for (int ch = 0; ch < 2; ++ch)
         {
            const float peak = dsp::peakAbs(channels[std::min(ch, numChannels - 1)], numSamples);
            float held = mOutputPeak[ch].load(std::memory_order_relaxed);
            while (peak > held && !mOutputPeak[ch].compare_exchange_weak(held, peak, std::memory_order_relaxed))
            {
            }
         }
      }

      float AudioGraphEngine::takeOutputPeak(int channel)
      {
         if (channel < 0 || channel > 1)
            return 0.0f;
         return mOutputPeak[channel].exchange(0.0f, std::memory_order_relaxed);
      }

      float* AudioGraphEngine::modulationSlotBuffer(int slot, int numSamples)
      {
         if (slot < 0 || slot >= mPreparedModulationSlots || numSamples > mPreparedBlockSize)
            return nullptr;
         return mModulationArena.data() + static_cast<size_t>(slot) * static_cast<size_t>(mPreparedBlockSize);
      }

      void AudioGraphEngine::processPiece(const AudioGraphSnapshot& graph,
                                          float* const* output,
                                          int hostChannels,
                                          int offset,
                                          int numSamples,
                                          float sampleRate)
      {
         const AudioProcessPlan& plan = graph.processPlan;
         advanceSmoothers(graph, numSamples, sampleRate);
         InputAudioBus::instance().consume(mInputScratch.data(), numSamples);

         const float bpm = mLiveBpm;
         const double beatStart = mBeatPosition;
         const double beatsPerPiece = static_cast<double>(numSamples) * bpm / (static_cast<double>(sampleRate) * 60.0);
         const double beatEnd = beatStart + beatsPerPiece;
         mBeatPosition = beatEnd;
         mPublishedBeat.store(beatEnd, std::memory_order_relaxed);

         const Piece piece{ graph,
                            plan,
                            offset,
                            numSamples,
                            sampleRate,
                            bpm,
                            beatStart,
                            beatEnd,
                            mAudioTimeSeconds,
                            static_cast<int>(plan.noteSourcePlans.size()),
                            static_cast<int>(plan.pulseSourceNodeIndices.size()) };

         runPulseSources(piece);
         // Performance notes are snapped once, before processors and audio modules read them.
         quantizeNotes(graph, mScratch->midiNoteScratch.data(), mMidiNoteCount);
         runNoteSources(piece);
         runModulationSources(piece);
         for (const auto& step : plan.steps)
            runAudioStep(piece, step);
         writeHostOutput(piece, output, hostChannels);
         mAudioTimeSeconds += static_cast<double>(numSamples) / sampleRate;
      }

      WasmAudioProcessContext AudioGraphEngine::pieceContext(const Piece& piece) const
      {
         WasmAudioProcessContext context;
         context.sampleRate = piece.sampleRate;
         context.numSamples = piece.numSamples;
         context.blockStartTimeSeconds = piece.startSeconds;
         context.beatStart = piece.beatStart;
         context.beatEnd = piece.beatEnd;
         context.bpm = piece.bpm;
         context.inputAudio = mInputScratch.data();
         return context;
      }

      void AudioGraphEngine::runModulationSources(const Piece& piece)
      {
         const AudioGraphSnapshot& graph = piece.graph;
         const AudioProcessPlan& plan = piece.plan;
         const int numSamples = piece.numSamples;
         auto& registry = WasmModuleAdapterRegistry::instance();
         const WasmAudioProcessContext base = pieceContext(piece);

         for (int lfoSlot = 0; lfoSlot < static_cast<int>(plan.modulationSourceNodeIndices.size()); ++lfoSlot)
         {
            const int lfoNodeIndex = plan.modulationSourceNodeIndices[static_cast<size_t>(lfoSlot)];
            if (lfoNodeIndex < 0 || static_cast<size_t>(lfoNodeIndex) >= graph.nodes.size())
               continue;
            const auto& node = graph.nodes[static_cast<size_t>(lfoNodeIndex)];
            float* buffer = modulationSlotBuffer(lfoSlot, numSamples);
            if (!buffer)
               continue;
            std::memset(buffer, 0, static_cast<size_t>(numSamples) * sizeof(float));
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            void* state = nullptr;
            if (!adapter)
               continue;
            if (!preparedState(lfoNodeIndex, node, state))
            {
               mSkippedNodes.fetch_add(1, std::memory_order_relaxed);
               continue;
            }
            // Note- or pulse-triggered sources (envelope, ramper) read the emitters that already ran.
            WasmAudioProcessContext context = base;
            if (lfoSlot < static_cast<int>(plan.modulationSourcePlans.size()))
            {
               const EventSourcePlan& sourcePlan = plan.modulationSourcePlans[static_cast<size_t>(lfoSlot)];
               context.hasNoteCable = sourcePlan.hasNoteCable;
               context.hasPulseCable = sourcePlan.hasPulseCable;
               notesFor(piece, sourcePlan.hasNoteCable, sourcePlan.noteSources, piece.noteSourceCount, context.notes,
                        context.noteCount);
               if (sourcePlan.hasPulseCable)
                  mergePulses(plan, sourcePlan.pulseSources, piece.pulseSourceCount, context.pulses, context.pulseCount);
            }
            adapter->processMono(state, liveParamsFor(graph, node), buffer, context);
         }
      }

      void AudioGraphEngine::silenceStep(const Piece& piece, const PlanStep& step)
      {
         const int numSamples = piece.numSamples;
         if (float* left = audioSlotBuffer(step.outBufferSlot, 0, numSamples))
         {
            std::memset(left, 0, static_cast<size_t>(numSamples) * sizeof(float));
            mSlotChannels[static_cast<size_t>(step.outBufferSlot)] = 1;
         }
         for (int auxSlot : piece.plan.auxOutputSlotsOf(step))
         {
            if (float* auxLeft = audioSlotBuffer(auxSlot, 0, numSamples))
            {
               std::memset(auxLeft, 0, static_cast<size_t>(numSamples) * sizeof(float));
               mSlotChannels[static_cast<size_t>(auxSlot)] = 1;
            }
         }
      }

      int AudioGraphEngine::gatherAudioInputs(const Piece& piece, const PlanStep& step, int& inputChannels)
      {
         const AudioProcessPlan& plan = piece.plan;
         const int numSamples = piece.numSamples;
         const auto inputSlots = plan.audioInputSlotsOf(step);
         const auto inputPorts = plan.audioInputPortsOf(step);
         int audioInputCount = 0;
         inputChannels = 1;
         for (size_t inputIndex = 0; inputIndex < inputSlots.size(); ++inputIndex)
         {
            const int inputSlot = inputSlots[inputIndex];
            const float* left = audioSlotBuffer(inputSlot, 0, numSamples);
            if (!left)
               continue;
            // Mono upmix is free: a mono slot hands out its L buffer as R.
            WasmAudioInput& input = mAudioInputScratch[static_cast<size_t>(audioInputCount)];
            input.numChannels = audioSlotChannels(inputSlot);
            input.channels[0] = left;
            input.channels[1] = input.numChannels == 2 ? audioSlotBuffer(inputSlot, 1, numSamples) : left;
            input.port = inputPorts[inputIndex];
            const size_t mixIndex = step.audioInputs.begin + inputIndex;
            const PlanChannelMix mix =
            mixIndex < plan.audioInputMix.size() ? plan.audioInputMix[mixIndex] : PlanChannelMix::AsIs;
            if (mix == PlanChannelMix::ToMono && input.numChannels == 2)
            {
               float* mono = mDownmixScratch.data() + static_cast<size_t>(audioInputCount) * static_cast<size_t>(mPreparedBlockSize);
               for (int i = 0; i < numSamples; ++i)
                  mono[i] = (input.channels[0][i] + input.channels[1][i]) * 0.5f;
               input.channels[0] = mono;
               input.channels[1] = mono;
               input.numChannels = 1;
            }
            else if (mix == PlanChannelMix::ToStereo)
            {
               input.numChannels = 2;
            }
            ++audioInputCount;
            inputChannels = std::max(inputChannels, input.numChannels);
         }
         return audioInputCount;
      }

      int AudioGraphEngine::prepareAuxOutputs(const Piece& piece, const PlanStep& step, int numChannels, float** auxChannels)
      {
         const int numSamples = piece.numSamples;
         int auxCount = 0;
         for (int auxSlot : piece.plan.auxOutputSlotsOf(step))
         {
            if (auxCount >= kMaxAuxAudioOutputs)
               break;
            float* auxLeft = audioSlotBuffer(auxSlot, 0, numSamples);
            float* auxRight = numChannels == 2 ? audioSlotBuffer(auxSlot, 1, numSamples) : nullptr;
            if (!auxLeft || (numChannels == 2 && !auxRight))
               break;
            std::memset(auxLeft, 0, static_cast<size_t>(numSamples) * sizeof(float));
            if (auxRight)
               std::memset(auxRight, 0, static_cast<size_t>(numSamples) * sizeof(float));
            auxChannels[auxCount * 2] = auxLeft;
            auxChannels[auxCount * 2 + 1] = auxRight;
            mSlotChannels[static_cast<size_t>(auxSlot)] = static_cast<uint8_t>(numChannels);
            ++auxCount;
         }
         return auxCount;
      }

      const float* AudioGraphEngine::sumModulation(const Piece& piece, const PlanStep& step)
      {
         const auto modSlots = piece.plan.modulationSlotsOf(step);
         if (modSlots.empty())
            return nullptr;
         const int numSamples = piece.numSamples;
         std::memset(mSummedModulation.data(), 0, static_cast<size_t>(numSamples) * sizeof(float));
         for (int modSlot : modSlots)
         {
            const float* modSource = modulationSlotBuffer(modSlot, numSamples);
            if (!modSource)
               continue;
            for (int i = 0; i < numSamples; ++i)
               mSummedModulation[static_cast<size_t>(i)] += modSource[i];
         }
         return mSummedModulation.data();
      }

      void AudioGraphEngine::runAudioStep(const Piece& piece, const PlanStep& step)
      {
         const AudioGraphSnapshot& graph = piece.graph;
         const int numSamples = piece.numSamples;
         if (step.nodeIndex < 0 || static_cast<size_t>(step.nodeIndex) >= graph.nodes.size())
            return;
         const auto& node = graph.nodes[static_cast<size_t>(step.nodeIndex)];
         float* channels[2] = { audioSlotBuffer(step.outBufferSlot, 0, numSamples),
                                audioSlotBuffer(step.outBufferSlot, 1, numSamples) };
         if (!channels[0])
            return;

         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(step.typeIndex);
         void* state = nullptr;
         if (adapter && !preparedState(step.nodeIndex, node, state))
         {
            // Never seen by prepareRuntimeStates: output silence rather than allocate here.
            silenceStep(piece, step);
            mSkippedNodes.fetch_add(1, std::memory_order_relaxed);
            return;
         }

         WasmAudioProcessContext context = pieceContext(piece);
         int inputChannels = 1;
         const int audioInputCount = gatherAudioInputs(piece, step, inputChannels);
         context.noteFrequencies = graph.musicScale.noteFrequency.data();
         context.hasNoteCable = step.hasNoteCable;
         context.hasPulseCable = step.hasPulseCable;
         context.hasAudioInput = !step.audioInputs.empty();
         context.audioInputs = audioInputCount > 0 ? mAudioInputScratch.data() : nullptr;
         context.audioInputCount = audioInputCount;
         context.inputChannels = inputChannels;

         const void* params = liveParamsFor(graph, node);
         const int numChannels =
         std::max(1, std::min(2, adapter ? adapter->outputChannelCount(params, context) : inputChannels));
         context.numChannels = numChannels;
         if (numChannels < 2)
            channels[1] = nullptr;
         for (int ch = 0; ch < numChannels; ++ch)
            std::memset(channels[ch], 0, static_cast<size_t>(numSamples) * sizeof(float));
         if (!adapter || adapter->sumsAudioInputs())
         {
            for (int c = 0; c < audioInputCount; ++c)
               accumulateAudioInput(mAudioInputScratch[static_cast<size_t>(c)], channels, numChannels, numSamples);
         }
         mSlotChannels[static_cast<size_t>(step.outBufferSlot)] = static_cast<uint8_t>(numChannels);

         // Extra Audio outputs (send): zeroed, as wide as the main output.
         float* auxChannels[2 * kMaxAuxAudioOutputs] = {};
         const int auxCount = prepareAuxOutputs(piece, step, numChannels, auxChannels);
         if (auxCount > 0)
         {
            context.auxOutputs = auxChannels;
            context.auxOutputCount = auxCount;
         }
         if (step.audioRole == WasmAudioRole::Sink)
            publishOutputPeaks(channels, numChannels, numSamples);

         notesFor(piece, step.hasNoteCable, step.noteSources, piece.noteSourceCount, context.notes, context.noteCount);
         if (step.hasPulseCable)
            mergePulses(piece.plan, step.pulseSources, piece.pulseSourceCount, context.pulses, context.pulseCount);
         context.modulationBuffer = sumModulation(piece, step);

         if (adapter)
            adapter->processAudio(state, params, channels, context);
      }

      void AudioGraphEngine::writeHostOutput(const Piece& piece, float* const* output, int hostChannels)
      {
         const AudioProcessPlan& plan = piece.plan;
         const int numSamples = piece.numSamples;
         const int outChannels = audioSlotChannels(plan.outputBufferSlot);
         const float* outBuffers[2] = { audioSlotBuffer(plan.outputBufferSlot, 0, numSamples),
                                        audioSlotBuffer(plan.outputBufferSlot, outChannels == 2 ? 1 : 0, numSamples) };
         if (!outBuffers[0])
            return;

         // The Output limiter normally makes this clamp a no-op; it remains the last guard when the limiter is off.
         if (hostChannels == 1 && outChannels == 2 && output[0])
         {
            float* out = output[0] + piece.offset;
            for (int i = 0; i < numSamples; ++i)
               out[i] = clampFloat((outBuffers[0][i] + outBuffers[1][i]) * 0.5f, -1.0f, 1.0f);
            return;
         }
         for (int ch = 0; ch < hostChannels; ++ch)
         {
            if (!output[ch])
               continue;
            float* out = output[ch] + piece.offset;
            for (int i = 0; i < numSamples; ++i)
               out[i] = clampFloat(outBuffers[ch][i], -1.0f, 1.0f);
         }
      }

   } // namespace wasm
} // namespace bespoke
