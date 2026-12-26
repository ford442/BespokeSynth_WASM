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
#include <limits>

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
         const float bpm = mLiveBpm;
         const double beatStart = mBeatPosition;
         const double beatsPerFrame = static_cast<double>(bpm) / (static_cast<double>(sampleRate) * 60.0);
         const double beatEnd = beatStart + static_cast<double>(numSamples) * beatsPerFrame;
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

         std::fill_n(mPulseSourceCounts.begin(), piece.pulseSourceCount, 0);
         std::fill_n(mNoteSourceCounts.begin(), piece.noteSourceCount, 0);
         const bool scenes = mScenesReady && !mSceneBanks.empty();
         if (scenes)
            beginScenePiece(piece); // reads the performance notes as played, before the scale snaps them
         // Performance notes are snapped once, before processors and audio modules read them.
         quantizeNotes(graph, mScratch->midiNoteScratch.data(), mMidiNoteCount);
         if (scenes)
         {
            // What triggers recalls runs first, so the rest can start over at the frames they fall on.
            runPulseSources(piece, piece, true);
            runNoteSources(piece, piece, true);
            collectSceneEvents(piece);
         }

         // One part, the whole piece, unless a recall or a morph's switch falls inside it: the
         // emitters after that frame then play with the new values.
         int partFrom = 0;
         double partBeat = beatStart;
         while (partFrom < numSamples)
         {
            int partTo = numSamples;
            double partEndBeat = beatEnd;
            if (scenes)
            {
               runSceneEvents(piece, partFrom, partBeat);
               partTo = nextSceneFrame(piece, partFrom, partEndBeat);
            }
            // Emitters run over the whole part and stamp each event with its frame.
            Piece part = piece;
            part.offset = offset + partFrom;
            part.numSamples = partTo - partFrom;
            part.beatStart = partBeat;
            part.beatEnd = partEndBeat;
            part.eventFrom = partFrom;
            part.eventTo = partTo < numSamples ? partTo : std::numeric_limits<int>::max();
            runPulseSources(piece, part, false);
            runNoteSources(piece, part, false);

            // Modules then run in sub-pieces that start where events do, so a note starts on its frame.
            int splits[kMaxEventSplits];
            const int splitCount = eventSplitFrames(piece, partFrom, partTo, splits, kMaxEventSplits);
            int from = partFrom;
            for (int k = 0; k <= splitCount; ++k)
            {
               const int to = k < splitCount ? splits[k] : partTo;
               if (to <= from)
                  continue;
               const int frames = to - from;
               Piece sub = piece;
               sub.offset = offset + from;
               sub.numSamples = frames;
               sub.beatStart = beatStart + static_cast<double>(from) * beatsPerFrame;
               sub.beatEnd = beatStart + static_cast<double>(to) * beatsPerFrame;
               sub.startSeconds = mAudioTimeSeconds;
               sub.eventFrom = from;
               // The last sub-piece also takes anything stamped past the end.
               sub.eventTo = to < numSamples ? to : std::numeric_limits<int>::max();
               advanceSmoothers(graph, frames, sampleRate);
               if (scenes)
                  advanceScenes(sub, frames, kControlPeriodFrames - mControlPhase - from);
               if (mLiveInput)
                  InputAudioBus::instance().consume(mInputScratch.data(), frames);
               else
                  std::fill_n(mInputScratch.data(), frames, 0.0f);
               runSteps(sub);
               writeHostOutput(sub, output, hostChannels);
               mAudioTimeSeconds += static_cast<double>(frames) / sampleRate;
               from = to;
            }
            partFrom = partTo;
            partBeat = partEndBeat;
         }
         if (scenes)
            publishSceneTaps(piece);
      }

      int AudioGraphEngine::eventSplitFrames(const Piece& piece, int from, int to, int* frames, int max) const
      {
         int count = 0;
         auto add = [&](int frame)
         {
            if (frame <= from || frame >= to)
               return;
            int at = count;
            while (at > 0 && frames[at - 1] > frame)
               --at;
            if (at > 0 && frames[at - 1] == frame)
               return;
            // Full: the event plays at the start of the sub-piece that holds it (slightly early).
            if (count >= max)
               return;
            for (int i = count; i > at; --i)
               frames[i] = frames[i - 1];
            frames[at] = frame;
            ++count;
         };
         for (int slot = 0; slot < piece.pulseSourceCount; ++slot)
         {
            const WasmPulseEvent* pulses = mPulseSourceScratch.data() + static_cast<size_t>(slot) * kMaxNoteEventsPerBlock;
            for (int i = 0; i < mPulseSourceCounts[static_cast<size_t>(slot)]; ++i)
               add(pulses[i].frameOffset);
         }
         for (int slot = 0; slot < piece.noteSourceCount; ++slot)
         {
            const WasmNoteEvent* notes = mNoteSourceScratch.data() + static_cast<size_t>(slot) * kMaxNoteEventsPerBlock;
            for (int i = 0; i < mNoteSourceCounts[static_cast<size_t>(slot)]; ++i)
               add(notes[i].frameOffset);
         }
         return count;
      }

      void AudioGraphEngine::runSteps(const Piece& piece)
      {
         const bool feedback = !piece.plan.feedbackLines.empty();
         if (feedback)
            loadFeedbackLines(piece);
         // Modulators and audio modules in one order: a modulator runs before what it modulates.
         for (const auto& step : piece.plan.steps)
         {
            if (step.kind == PlanStepKind::Modulation)
               runModulationStep(piece, step);
            else
               runAudioStep(piece, step);
            if (!step.feedbackWrites.empty())
               storeFeedbackLines(piece, step);
         }
         if (feedback)
            mFeedbackPos = (mFeedbackPos + piece.numSamples) % kFeedbackDelayFrames;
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

      void AudioGraphEngine::runModulationStep(const Piece& piece, const PlanStep& step)
      {
         const AudioGraphSnapshot& graph = piece.graph;
         const int numSamples = piece.numSamples;
         if (step.nodeIndex < 0 || static_cast<size_t>(step.nodeIndex) >= graph.nodes.size())
            return;
         const auto& node = graph.nodes[static_cast<size_t>(step.nodeIndex)];
         float* buffer = modulationSlotBuffer(step.outBufferSlot, numSamples);
         if (!buffer)
            return;
         std::memset(buffer, 0, static_cast<size_t>(numSamples) * sizeof(float));
         float* auxModulation[kMaxAuxModulationOutputs] = {};
         int auxCount = 0;
         for (int output = 1; output < step.modulationOutputs && auxCount < kMaxAuxModulationOutputs; ++output)
         {
            float* aux = modulationSlotBuffer(step.outBufferSlot + output, numSamples);
            if (!aux)
               break;
            std::memset(aux, 0, static_cast<size_t>(numSamples) * sizeof(float));
            auxModulation[auxCount++] = aux;
         }
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(step.typeIndex);
         void* state = nullptr;
         if (!adapter)
            return;
         if (!preparedState(step.nodeIndex, node, state))
         {
            mSkippedNodes.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         // Note- or pulse-triggered sources (envelope, ramper) read the emitters that already ran.
         WasmAudioProcessContext context = pieceContext(piece);
         context.hasNoteCable = step.hasNoteCable;
         context.hasPulseCable = step.hasPulseCable;
         context.noteSourceKey = step.noteSourceKey;
         notesFor(piece, step.hasNoteCable, step.noteSources, piece.noteSourceCount, context.notes, context.noteCount);
         if (step.hasPulseCable)
            mergePulses(piece, step.pulseSources, piece.pulseSourceCount, context.pulses, context.pulseCount);
         context.modulationBuffer = sumModulation(piece, step);
         context.auxModulation = auxCount > 0 ? auxModulation : nullptr;
         context.auxModulationCount = auxCount;
         const void* params = paramsForPiece(piece, step.nodeIndex, node, *adapter, &context);
         adapter->processMono(state, params, buffer, context);
         clearParamSignals(piece, step.nodeIndex);
         if (signalsWatched() && signalHeadOf(step.nodeIndex, node.id) >= 0)
         {
            captureSignal(step.nodeIndex, node.id, SignalTapKind::Modulation, 0, buffer, nullptr, numSamples);
            for (int aux = 0; aux < auxCount; ++aux)
               captureSignal(step.nodeIndex, node.id, SignalTapKind::Modulation, aux + 1, auxModulation[aux], nullptr,
                             numSamples);
            captureSignalPhase(step.nodeIndex, node.id, adapter->tapPhase(state, params, piece.beatEnd));
         }
         sampleHeldRoutes(piece, step);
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
            // A faster path waits for the step's slowest input (latency compensation).
            const int delay = mixIndex < plan.audioInputDelays.size() ? plan.audioInputDelays[mixIndex] : 0;
            if (delay > 0)
               delayAudioInput(piece, mixIndex, delay, audioInputCount, input);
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
         const auto signals = piece.plan.modulationInputsOf(step);
         if (signals.empty())
            return nullptr;
         const int numSamples = piece.numSamples;
         std::memset(mSummedModulation.data(), 0, static_cast<size_t>(numSamples) * sizeof(float));
         for (const PlanSignal& signal : signals)
            accumulateSignal(mSummedModulation.data(), signal, 1.0f, 0.0f, numSamples);
         return mSummedModulation.data();
      }

      float AudioGraphEngine::downstreamReleaseMs(const Piece& piece, const PlanStep& step) const
      {
         float longest = 0.0f;
         for (int nodeIndex : piece.plan.releaseEnvelopesOf(step))
         {
            if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= piece.graph.nodes.size())
               continue;
            const auto& node = piece.graph.nodes[static_cast<size_t>(nodeIndex)];
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
            const void* params = liveParamsFor(piece.graph, node);
            if (adapter && params)
               longest = std::max(longest, adapter->voiceReleaseMs(params));
         }
         return longest;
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
         context.noteSourceKey = step.noteSourceKey;
         context.downstreamReleaseMs = downstreamReleaseMs(piece, step);
         context.audioInputs = audioInputCount > 0 ? mAudioInputScratch.data() : nullptr;
         context.audioInputCount = audioInputCount;
         context.inputChannels = inputChannels;

         const void* params = adapter ? paramsForPiece(piece, step.nodeIndex, node, *adapter, &context)
                                      : liveParamsFor(graph, node);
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
            mergePulses(piece, step.pulseSources, piece.pulseSourceCount, context.pulses, context.pulseCount);
         context.modulationBuffer = sumModulation(piece, step);

         if (adapter)
         {
            adapter->processAudio(state, params, channels, context);
            clearParamSignals(piece, step.nodeIndex);
         }
         if (mStemCount > 0)
            captureStem(piece, node.id, channels, numChannels);
         if (signalsWatched() && signalHeadOf(step.nodeIndex, node.id) >= 0)
         {
            captureSignal(step.nodeIndex, node.id, SignalTapKind::Audio, 0, channels[0], channels[1], numSamples);
            for (int aux = 0; aux < auxCount; ++aux)
            {
               captureSignal(step.nodeIndex, node.id, SignalTapKind::Audio, aux + 1, auxChannels[aux * 2],
                             auxChannels[aux * 2 + 1], numSamples);
            }
            if (adapter)
               captureSignalPhase(step.nodeIndex, node.id, adapter->tapPhase(state, params, piece.beatEnd));
         }
         if (adapter && adapter->tapKind() == WasmTapKind::Audio)
         {
            if (ModuleTap* tap = tapFor(step.nodeIndex, node.id))
            {
               writeTap(*tap, channels[0], numChannels > 1 ? channels[1] : channels[0], numSamples);
               adapter->writeTapData(state, params, tap->data);
            }
         }
         sampleHeldRoutes(piece, step);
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
