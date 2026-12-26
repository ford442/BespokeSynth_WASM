/**
 * BespokeSynth WASM - Audio graph processor: scheduler (note ring, timed notes, block pieces)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include "BespokeWasm/AudioRtGuard.h"
#include "BespokeWasm/ScriptNoteQueue.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      void AudioGraphEngine::queueNote(const NoteMessage& note)
      {
         const uint32_t write = mNoteWriteIndex.load(std::memory_order_relaxed);
         if (note.isExpression)
         {
            const uint32_t read = mNoteReadIndex.load(std::memory_order_acquire);
            const uint32_t queued = (write + kMaxNoteRingCapacity - read) % kMaxNoteRingCapacity;
            if (sanitizeNoteId(note.noteId) == 0 || queued >= kMaxNoteRingCapacity / 2)
            {
               mExpressionsDropped.fetch_add(1, std::memory_order_relaxed);
               return;
            }
         }
         const uint32_t nextWrite = (write + 1) % kMaxNoteRingCapacity;
         if (nextWrite == mNoteReadIndex.load(std::memory_order_acquire))
         {
            mNoteDropCount.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         mScratch->noteRing[write] = note;
         mNoteWriteIndex.store(nextWrite, std::memory_order_release);
      }

      bool AudioGraphEngine::popRingNote(NoteMessage& note)
      {
         const uint32_t read = mNoteReadIndex.load(std::memory_order_relaxed);
         if (read == mNoteWriteIndex.load(std::memory_order_acquire))
            return false;
         note = mScratch->noteRing[read];
         mNoteReadIndex.store((read + 1) % kMaxNoteRingCapacity, std::memory_order_release);
         return true;
      }

      void AudioGraphEngine::dropStoppedGestures(int first, int count)
      {
         auto& gestures = mScratch->stoppedGestures;
         std::copy(gestures.begin() + first + count, gestures.begin() + mStoppedGestureCount, gestures.begin() + first);
         mStoppedGestureCount -= count;
      }

      void AudioGraphEngine::foldGestureWhileStopped(const NoteMessage& note)
      {
         if (note.noteId == 0)
            return;
         auto& gestures = mScratch->stoppedGestures;
         int index = 0;
         while (index < mStoppedGestureCount && gestures[static_cast<size_t>(index)].noteId != note.noteId)
            ++index;
         if (index < mStoppedGestureCount)
         {
            NoteMessage& kept = gestures[static_cast<size_t>(index)];
            if (note.isExpression)
            {
               kept.expression = note.expression;
               return;
            }
            if (!note.isNoteOn && kept.isNoteOn)
            {
               dropStoppedGestures(index, 1); // began and ended while stopped: no voice has it
               return;
            }
         }
         else
         {
            if (mStoppedGestureCount == kMaxStoppedGestures)
            {
               // Forget the oldest, but never a note-off: some voice waits for it.
               int oldest = 0;
               while (oldest < mStoppedGestureCount && !gestures[static_cast<size_t>(oldest)].isNoteOn &&
                      !gestures[static_cast<size_t>(oldest)].isExpression)
                  ++oldest;
               if (oldest == mStoppedGestureCount)
                  return;
               dropStoppedGestures(oldest, 1);
            }
            index = mStoppedGestureCount++;
         }
         gestures[static_cast<size_t>(index)] = note;
         gestures[static_cast<size_t>(index)].timestamp = 0.0;
      }

      void AudioGraphEngine::foldNoteWhileStopped(const NoteMessage& note)
      {
         if (note.isExpression)
         {
            foldGestureWhileStopped(note);
            return;
         }
         if (note.pitch < 0 || note.pitch >= 128)
            return;
         if (note.scriptModuleId >= 0)
         {
            // A stopped Script module emits nothing; its note-offs still go out on Play so held voices let go.
            if (!note.isNoteOn)
               (void)pushScriptNote(note.scriptModuleId, { note.pitch, 0.0f, false, note.channel });
            return;
         }
         if (note.noteId != 0)
         {
            foldGestureWhileStopped(note);
            return;
         }
         auto& scratch = *mScratch;
         const size_t pitch = static_cast<size_t>(note.pitch);
         const int channel = note.channel & 0x0f;
         const auto bit = static_cast<uint16_t>(1u << channel);
         if ((scratch.stoppedTouched[pitch] & bit) == 0)
            ++mStoppedTouchedCount;
         scratch.stoppedTouched[pitch] = static_cast<uint16_t>(scratch.stoppedTouched[pitch] | bit);
         if (note.isNoteOn)
         {
            scratch.stoppedHeld[pitch] = static_cast<uint16_t>(scratch.stoppedHeld[pitch] | bit);
            scratch.stoppedVelocity[pitch * 16u + static_cast<size_t>(channel)] = note.velocity;
         }
         else
         {
            scratch.stoppedHeld[pitch] = static_cast<uint16_t>(scratch.stoppedHeld[pitch] & ~bit);
         }
      }

      void AudioGraphEngine::absorbQueuedNotesWhileStopped()
      {
         // Pending notes were queued before anything still in the ring.
         for (int i = 0; i < mPendingCount; ++i)
            foldNoteWhileStopped(mScratch->pending[static_cast<size_t>(i)]);
         mPendingCount = 0;
         for (int i = 0; i < mPendingExpressionCount; ++i)
            foldNoteWhileStopped(mScratch->pendingExpressions[static_cast<size_t>(i)]);
         mPendingExpressionCount = 0;
         NoteMessage note;
         while (popRingNote(note))
            foldNoteWhileStopped(note);
      }

      bool AudioGraphEngine::emitStoppedNotes()
      {
         auto& scratch = *mScratch;
         mBlockNoteCount = 0;
         for (int pitch = 0; pitch < 128 && mStoppedTouchedCount > 0; ++pitch)
         {
            uint16_t& touched = scratch.stoppedTouched[static_cast<size_t>(pitch)];
            for (int channel = 0; channel < 16 && touched != 0; ++channel)
            {
               const auto bit = static_cast<uint16_t>(1u << channel);
               if ((touched & bit) == 0)
                  continue;
               if (mBlockNoteCount >= kMaxNoteEventsPerBlock)
                  return false;
               const bool held = (scratch.stoppedHeld[static_cast<size_t>(pitch)] & bit) != 0;
               BlockNote& out = scratch.blockNotes[static_cast<size_t>(mBlockNoteCount++)];
               out.offset = 0;
               out.note = NoteMessage{};
               out.note.pitch = pitch;
               out.note.channel = channel;
               out.note.isNoteOn = held;
               out.note.velocity =
               held ? scratch.stoppedVelocity[static_cast<size_t>(pitch) * 16u + static_cast<size_t>(channel)] : 0.0f;
               touched = static_cast<uint16_t>(touched & ~bit);
               --mStoppedTouchedCount;
            }
         }
         scratch.stoppedHeld.fill(0);
         int done = 0;
         for (; done < mStoppedGestureCount; ++done)
         {
            const NoteMessage& gesture = scratch.stoppedGestures[static_cast<size_t>(done)];
            if (gesture.isExpression)
               holdExpression(gesture);
            else if (mBlockNoteCount < kMaxNoteEventsPerBlock)
               scratch.blockNotes[static_cast<size_t>(mBlockNoteCount++)] = { 0, gesture };
            else
               break;
         }
         dropStoppedGestures(0, done);
         return mStoppedGestureCount == 0;
      }

      int AudioGraphEngine::takeQueuedNotes(NoteMessage* dst, int maxNotes)
      {
         int count = 0;
         auto& scratch = *mScratch;
         for (int pitch = 0; pitch < 128 && dst && mStoppedTouchedCount > 0; ++pitch)
         {
            uint16_t& touched = scratch.stoppedTouched[static_cast<size_t>(pitch)];
            for (int channel = 0; channel < 16 && touched != 0 && count < maxNotes; ++channel)
            {
               const auto bit = static_cast<uint16_t>(1u << channel);
               if ((touched & bit) == 0)
                  continue;
               NoteMessage& note = dst[count++];
               note = NoteMessage{};
               note.pitch = pitch;
               note.channel = channel;
               note.isNoteOn = (scratch.stoppedHeld[static_cast<size_t>(pitch)] & bit) != 0;
               note.velocity =
               note.isNoteOn ? scratch.stoppedVelocity[static_cast<size_t>(pitch) * 16u + static_cast<size_t>(channel)]
                             : 0.0f;
               touched = static_cast<uint16_t>(touched & ~bit);
               --mStoppedTouchedCount;
            }
         }
         if (dst && mStoppedTouchedCount == 0 && mStoppedGestureCount > 0)
         {
            const int taken = std::min(mStoppedGestureCount, std::max(0, maxNotes - count));
            std::copy(scratch.stoppedGestures.begin(), scratch.stoppedGestures.begin() + taken, dst + count);
            dropStoppedGestures(0, taken);
            count += taken;
         }
         if (dst && mPendingCount > 0)
         {
            const int taken = std::min(mPendingCount, std::max(0, maxNotes - count));
            auto& pending = scratch.pending;
            std::copy(pending.begin(), pending.begin() + taken, dst + count);
            std::copy(pending.begin() + taken, pending.begin() + mPendingCount, pending.begin());
            mPendingCount -= taken;
            count += taken;
         }
         if (dst && mPendingCount == 0 && mPendingExpressionCount > 0)
         {
            const int taken = std::min(mPendingExpressionCount, std::max(0, maxNotes - count));
            auto& pending = scratch.pendingExpressions;
            std::copy(pending.begin(), pending.begin() + taken, dst + count);
            std::copy(pending.begin() + taken, pending.begin() + mPendingExpressionCount, pending.begin());
            mPendingExpressionCount -= taken;
            count += taken;
         }
         NoteMessage note;
         while (dst && count < maxNotes && popRingNote(note))
            dst[count++] = note;
         return count;
      }

      void AudioGraphEngine::holdExpression(const NoteMessage& message)
      {
         auto& pending = mScratch->pendingExpressions;
         const bool full = mPendingExpressionCount == kMaxPendingExpressions;
         // The newest entry of the gesture: an untimed value replaces an untimed one, and when the
         // list is full any value replaces the one before it.
         for (int i = mPendingExpressionCount - 1; i >= 0; --i)
         {
            NoteMessage& held = pending[static_cast<size_t>(i)];
            if (held.noteId != message.noteId)
               continue;
            if (full || (held.timestamp <= 0.0 && message.timestamp <= 0.0))
            {
               held = message;
               return;
            }
            break;
         }
         if (full)
         {
            mExpressionsDropped.fetch_add(1, std::memory_order_relaxed);
            return;
         }
         pending[static_cast<size_t>(mPendingExpressionCount++)] = message;
      }

      void AudioGraphEngine::collectBlockExpressions(double hostTimeSeconds, int numSamples, float sampleRate)
      {
         mBlockExpressionCount = 0;
         if (mPendingExpressionCount == 0)
            return;
         auto& scratch = *mScratch;
         const bool clocked = hostTimeSeconds >= 0.0 && sampleRate > 0.0f;
         const double horizonFrames = kMaxScheduleAheadSeconds * static_cast<double>(sampleRate);
         int kept = 0;
         for (int i = 0; i < mPendingExpressionCount; ++i)
         {
            const NoteMessage message = scratch.pendingExpressions[static_cast<size_t>(i)];
            int frame = 0;
            bool wait = false;
            if (clocked && message.timestamp > 0.0)
            {
               const double due = std::round((message.timestamp - hostTimeSeconds) * static_cast<double>(sampleRate));
               if (due >= static_cast<double>(numSamples) && due < horizonFrames)
                  wait = true;
               else if (due > 0.0 && due < static_cast<double>(numSamples))
                  frame = static_cast<int>(due);
            }
            // The gesture's own note-on goes first, whether it waits for a later block...
            for (int n = 0; n < mPendingCount && !wait; ++n)
               wait = scratch.pending[static_cast<size_t>(n)].noteId == message.noteId &&
                      scratch.pending[static_cast<size_t>(n)].isNoteOn;
            for (int k = 0; k < kept && !wait; ++k)
               wait = scratch.pendingExpressions[static_cast<size_t>(k)].noteId == message.noteId;
            // ...or starts inside this one.
            for (int n = 0; n < mBlockNoteCount; ++n)
            {
               const BlockNote& note = scratch.blockNotes[static_cast<size_t>(n)];
               if (note.note.noteId == message.noteId && note.note.isNoteOn)
                  frame = std::max(frame, note.offset);
            }
            const int sinceGrid = (frame + mControlPhase) % kControlPeriodFrames;
            const int offset = sinceGrid == 0 ? frame : frame + (kControlPeriodFrames - sinceGrid);
            if (offset >= numSamples)
               wait = true;
            bool replaced = false;
            for (int b = 0; b < mBlockExpressionCount && !wait && !replaced; ++b)
            {
               BlockNote& due = scratch.blockExpressions[static_cast<size_t>(b)];
               if (due.offset == offset && due.note.noteId == message.noteId)
               {
                  due.note = message;
                  replaced = true;
               }
            }
            if (replaced)
               continue;
            if (!wait && mBlockExpressionCount < kMaxBlockExpressions)
               scratch.blockExpressions[static_cast<size_t>(mBlockExpressionCount++)] = { offset, message };
            else
               scratch.pendingExpressions[static_cast<size_t>(kept++)] = message;
         }
         mPendingExpressionCount = kept;
      }

      void AudioGraphEngine::deliverExpressions(const AudioGraphSnapshot& graph, int offset)
      {
         for (int i = 0; i < mBlockExpressionCount; ++i)
         {
            const BlockNote& due = mScratch->blockExpressions[static_cast<size_t>(i)];
            if (due.offset != offset)
               continue;
            if (mMidiNoteCount >= kMaxNoteEventsPerBlock)
            {
               mExpressionsDropped.fetch_add(1, std::memory_order_relaxed);
               continue;
            }
            WasmNoteEvent& event = mScratch->midiNoteScratch[static_cast<size_t>(mMidiNoteCount++)];
            event = WasmNoteEvent{};
            event.kind = NoteEventKind::Expression;
            event.noteId = due.note.noteId;
            event.expression = due.note.expression;
            mExpressionsApplied.fetch_add(1, std::memory_order_relaxed);
            if (due.note.echoMidiOut && !graph.processPlan.performanceNotesProcessed)
               pushMidiOut(&event, 1);
         }
      }

      void AudioGraphEngine::collectBlockNotes(double hostTimeSeconds, int numSamples, float sampleRate)
      {
         auto& scratch = *mScratch;
         NoteMessage incoming;
         while (mPendingCount < kMaxPendingNotes && popRingNote(incoming))
         {
            if (incoming.isExpression)
               holdExpression(incoming);
            else
               scratch.pending[static_cast<size_t>(mPendingCount++)] = incoming;
         }

         const bool clocked = hostTimeSeconds >= 0.0 && sampleRate > 0.0f;
         const double horizonFrames = kMaxScheduleAheadSeconds * static_cast<double>(sampleRate);
         auto sameKey = [](const NoteMessage& a, const NoteMessage& b)
         {
            return a.pitch == b.pitch && a.channel == b.channel && a.scriptModuleId == b.scriptModuleId;
         };

         mBlockNoteCount = 0;
         int kept = 0;
         for (int i = 0; i < mPendingCount; ++i)
         {
            const NoteMessage note = scratch.pending[static_cast<size_t>(i)];
            const bool timed = clocked && note.timestamp > 0.0;
            bool wait = false;
            bool late = false;
            int offset = 0;
            if (timed)
            {
               const double frame =
               std::round((note.timestamp - hostTimeSeconds) * static_cast<double>(sampleRate));
               if (frame >= static_cast<double>(numSamples) && frame < horizonFrames)
                  wait = true;
               else if (frame < 0.0)
                  late = true;
               else if (frame < static_cast<double>(numSamples))
                  offset = static_cast<int>(frame);
               // Beyond the horizon (or not finite): now.
            }
            // A note waits while an earlier one for the same key does (a later block, or the cap).
            for (int k = 0; k < kept && !wait; ++k)
               wait = sameKey(scratch.pending[static_cast<size_t>(k)], note);
            if (!wait && mBlockNoteCount >= kMaxNoteEventsPerBlock)
               wait = true;
            if (wait)
            {
               scratch.pending[static_cast<size_t>(kept++)] = note;
               continue;
            }
            // ...and never starts before an earlier one for the same key in this block.
            for (int b = 0; b < mBlockNoteCount; ++b)
            {
               const BlockNote& earlier = scratch.blockNotes[static_cast<size_t>(b)];
               if (sameKey(earlier.note, note))
                  offset = std::max(offset, earlier.offset);
            }
            if (timed)
            {
               mTimedNotes.fetch_add(1, std::memory_order_relaxed);
               if (late)
                  mLateNotes.fetch_add(1, std::memory_order_relaxed);
            }
            // Sorted by offset; a note goes after the ones already at its offset.
            int at = mBlockNoteCount++;
            while (at > 0 && scratch.blockNotes[static_cast<size_t>(at - 1)].offset > offset)
            {
               scratch.blockNotes[static_cast<size_t>(at)] = scratch.blockNotes[static_cast<size_t>(at - 1)];
               --at;
            }
            scratch.blockNotes[static_cast<size_t>(at)] = { offset, note };
         }
         mPendingCount = kept;
      }

      void AudioGraphEngine::deliverNote(const AudioGraphSnapshot& graph, const NoteMessage& note)
      {
         WasmNoteEvent event{ note.pitch, note.velocity, note.isNoteOn, note.channel };
         event.noteId = note.noteId;
         event.expression = note.expression;
         if (note.scriptModuleId >= 0)
         {
            // The Script adapter drains its queue when the plan reaches it in this piece.
            (void)pushScriptNote(note.scriptModuleId, event);
            return;
         }
         if (mMidiNoteCount >= kMaxNoteEventsPerBlock)
            return;
         mScratch->midiNoteScratch[static_cast<size_t>(mMidiNoteCount++)] = event;
         if (note.echoMidiOut && !graph.processPlan.performanceNotesProcessed)
            pushMidiOut(&event, 1);
      }

      void AudioGraphEngine::processBlock(const AudioGraphSnapshot& graph,
                                          float* const* output,
                                          int numOutputChannels,
                                          int numSamples,
                                          float sampleRate,
                                          double hostTimeSeconds)
      {
         if (!output || numOutputChannels <= 0 || numSamples <= 0)
            return;
         AudioRtScope rtScope;

         const int hostChannels = std::min(numOutputChannels, 2);
         for (int ch = 0; ch < hostChannels; ++ch)
         {
            if (output[ch])
               std::memset(output[ch], 0, static_cast<size_t>(numSamples) * sizeof(float));
         }
         // Stems are silent wherever their module does not run this block (stopped, bypassed).
         for (int stem = 0; stem < mStemCount; ++stem)
         {
            for (int ch = 0; ch < 2; ++ch)
               std::memset(stemBuffer(stem, ch), 0, static_cast<size_t>(std::min(numSamples, kMaxBlockSize)) * sizeof(float));
         }

         adoptSnapshot(graph);
         drainParamQueue(graph);
         mPublishedBpm.store(mLiveBpm, std::memory_order_relaxed);
         mPublishedPlaying.store(mLivePlaying, std::memory_order_relaxed);

         if (!mLivePlaying || sampleRate <= 0.0f)
         {
            if (!mLivePlaying)
            {
               mBeatPosition = 0.0;
               mPublishedBeat.store(0.0, std::memory_order_relaxed);
               releaseScenes(graph);
               resetEventSourceState();
               flushMidiOutHeld();
               mTransportWasPlaying = false;
               // Hard mute while stopped, but keep the ring empty: keys played now collapse to
               // their final state instead of replaying as a burst on Play.
               absorbQueuedNotesWhileStopped();
            }
            return;
         }

         const AudioProcessPlan& plan = graph.processPlan;
         if (!plan.valid || plan.hasCycle)
            return;

         if (numSamples > mPreparedBlockSize ||
             plan.bufferSlotCount > mPreparedAudioSlots ||
             plan.modulationSlotCount > mPreparedModulationSlots ||
             static_cast<int>(mInputScratch.size()) < numSamples)
            return;
         if (mFeedbackRing.size() < plan.feedbackLines.size() * 2u * static_cast<size_t>(kFeedbackDelayFrames) ||
             mFeedbackChannels.size() < plan.feedbackLines.size() ||
             mCompensationArena.size() < static_cast<size_t>(plan.compensationFrames) * 2u ||
             mCompensationOffset.size() < plan.audioInputDelays.size() ||
             mCompensationScratch.size() <
             static_cast<size_t>(plan.maxAudioFanIn) * 2u * static_cast<size_t>(mPreparedBlockSize))
         {
            mSkippedNodes.fetch_add(graph.nodes.size(), std::memory_order_relaxed);
            return;
         }
         syncFeedbackLines(plan);
         syncCompensation(plan);
         // Event and input scratch are sized by prepareRuntimeStates for this plan.
         if (mNoteSourceCounts.size() < plan.noteSourcePlans.size() ||
             mPulseSourceCounts.size() < plan.pulseSourceNodeIndices.size() ||
             mAudioInputScratch.size() < static_cast<size_t>(plan.maxAudioFanIn) ||
             mDownmixScratch.size() < static_cast<size_t>(plan.maxAudioFanIn) * static_cast<size_t>(mPreparedBlockSize))
         {
            mSkippedNodes.fetch_add(graph.nodes.size(), std::memory_order_relaxed);
            return;
         }

         if (!mTransportWasPlaying)
         {
            // Notes queued while nobody processed the engine (SDL / ring hosts pause with the
            // transport) are folded in now, then go out as one event per key.
            absorbQueuedNotesWhileStopped();
            mTransportWasPlaying = true;
            releaseScenes(graph); // a host that stops calling this with the transport did not see the stop
            settleSmoothers(graph);
            mControlPhase = 0; // the control grid starts at Play
            clearFeedbackLines(); // a loop starts from silence, not from where it was stopped
         }
         if (mStoppedTouchedCount > 0 || mStoppedGestureCount > 0)
         {
            if (!emitStoppedNotes())
               absorbQueuedNotesWhileStopped(); // keep later notes behind the remaining keys
         }
         else
         {
            collectBlockNotes(hostTimeSeconds, numSamples, sampleRate);
         }
         collectBlockExpressions(hostTimeSeconds, numSamples, sampleRate);

         // A piece ends at the next note offset or the next control-period boundary, whichever
         // comes first. The grid makes block-rate controls independent of the host's block size,
         // and keeps every piece within a feedback ring's length, so its delay is exact.
         const auto& blockNotes = mScratch->blockNotes;
         int start = 0;
         int next = 0;
         int noteSplits = 0;
         while (start < numSamples)
         {
            mMidiNoteCount = 0;
            while (next < mBlockNoteCount && blockNotes[static_cast<size_t>(next)].offset <= start)
               deliverNote(graph, blockNotes[static_cast<size_t>(next++)].note);
            if (mBlockExpressionCount > 0 && mControlPhase == 0)
               deliverExpressions(graph, start);
            const int noteEnd = next < mBlockNoteCount ? blockNotes[static_cast<size_t>(next)].offset : numSamples;
            noteSplits += noteEnd < numSamples ? 1 : 0;
            const int end = std::min(noteEnd, start + (kControlPeriodFrames - mControlPhase));
            processPiece(graph, output, hostChannels, start, end - start, sampleRate);
            mControlPhase = (mControlPhase + (end - start)) % kControlPeriodFrames;
            start = end;
         }
         if (noteSplits > 0) // a timed note split the block (cuts for feedback rings don't count)
            mSplitBlocks.fetch_add(1, std::memory_order_relaxed);
         mBlockNoteCount = 0;
         mBlockExpressionCount = 0;
      }

   } // namespace wasm
} // namespace bespoke
