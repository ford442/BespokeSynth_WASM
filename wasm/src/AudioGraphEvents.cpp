/**
 * BespokeSynth WASM - Audio graph processor: event routing (pulse and note emitters, MIDI out)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include "BespokeWasm/ScaleQuantize.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      WasmNoteEvent* AudioGraphEngine::noteSourceEvents(int slot)
      {
         return mNoteSourceScratch.data() + static_cast<size_t>(slot) * static_cast<size_t>(kMaxNoteEventsPerBlock);
      }

      WasmPulseEvent* AudioGraphEngine::pulseSourceEvents(int slot)
      {
         return mPulseSourceScratch.data() + static_cast<size_t>(slot) * static_cast<size_t>(kMaxNoteEventsPerBlock);
      }

      void AudioGraphEngine::quantizeNotes(const AudioGraphSnapshot& graph, WasmNoteEvent* notes, int count)
      {
         if (!notes || count <= 0)
            return;
         for (int i = 0; i < count; ++i)
         {
            if (!isExpressionEvent(notes[i])) // addresses a note id; it has no pitch
               notes[i].pitch = quantizeMidiPitch(notes[i].pitch, graph.musicScale);
         }
      }

      namespace
      {
         /** `frame` of the whole piece, kept inside the part of it that was rendered. */
         int frameInPart(int frame, int partStart, int partFrames)
         {
            return std::clamp(frame, partStart, partStart + partFrames - 1);
         }
      }

      void AudioGraphEngine::stampPulseFrames(const Piece& whole, const Piece& piece, WasmPulseEvent* pulses, int count)
      {
         for (int i = 0; i < count; ++i)
            pulses[i].frameOffset = frameInPart(
            engine_detail::frameOfBeat(whole.beatStart, whole.beatEnd, whole.numSamples, pulses[i].timeBeats),
            piece.eventFrom, piece.numSamples);
      }

      void AudioGraphEngine::stampNoteFrames(const Piece& whole, const Piece& piece, WasmNoteEvent* notes, int count)
      {
         for (int i = 0; i < count; ++i)
         {
            // Without a beat an event keeps its frame (a processor's copy of its input's frame, or 0).
            const int frame =
            notes[i].timeBeats >= 0.0
            ? engine_detail::frameOfBeat(whole.beatStart, whole.beatEnd, whole.numSamples, notes[i].timeBeats)
            : notes[i].frameOffset + piece.eventFrom;
            notes[i].frameOffset = frameInPart(frame, piece.eventFrom, piece.numSamples);
         }
      }

      void AudioGraphEngine::mergePulses(const Piece& piece,
                                         PlanRange sources,
                                         int limit,
                                         const WasmPulseEvent*& merged,
                                         int& mergedCount)
      {
         auto& scratch = *mScratch;
         mergedCount = 0;
         for (int scratchSlot : piece.plan.pulseScratchSlotsOf(sources))
         {
            // Plan order guarantees upstream slots (all below `limit`) were filled earlier this piece.
            if (scratchSlot < 0 || scratchSlot >= limit)
               continue;
            const int count = mPulseSourceCounts[static_cast<size_t>(scratchSlot)];
            const WasmPulseEvent* pulses = pulseSourceEvents(scratchSlot);
            for (int i = 0; i < count && mergedCount < kMaxNoteEventsPerBlock; ++i)
            {
               if (pulses[i].frameOffset < piece.eventFrom || pulses[i].frameOffset >= piece.eventTo)
                  continue;
               WasmPulseEvent& out = scratch.mergedPulses[static_cast<size_t>(mergedCount++)];
               out = pulses[i];
               out.frameOffset -= piece.eventFrom;
            }
         }
         merged = mergedCount > 0 ? scratch.mergedPulses.data() : nullptr;
      }

      void AudioGraphEngine::mergeNotes(const Piece& piece,
                                        PlanRange sources,
                                        int limit,
                                        const WasmNoteEvent*& merged,
                                        int& mergedCount)
      {
         auto& scratch = *mScratch;
         mergedCount = 0;
         const auto slots = piece.plan.noteScratchSlotsOf(sources);
         const auto filters = piece.plan.notePortFiltersOf(sources);
         for (size_t cable = 0; cable < slots.size() && cable < filters.size(); ++cable)
         {
            const int upstream = slots[cable];
            const int portFilter = filters[cable];
            if (upstream < 0 || upstream >= limit)
               continue;
            const int count = mNoteSourceCounts[static_cast<size_t>(upstream)];
            const WasmNoteEvent* upstreamNotes = noteSourceEvents(upstream);
            for (int i = 0; i < count && mergedCount < kMaxNoteEventsPerBlock; ++i)
            {
               const WasmNoteEvent& note = upstreamNotes[i];
               // Expression goes out of every Note output: its id says which notes it is for.
               if (portFilter >= 0 && note.outputPort != portFilter && !isExpressionEvent(note))
                  continue;
               if (note.frameOffset < piece.eventFrom || note.frameOffset >= piece.eventTo)
                  continue;
               WasmNoteEvent& out = scratch.mergedNotes[static_cast<size_t>(mergedCount++)];
               out = note;
               out.frameOffset -= piece.eventFrom;
            }
         }
         merged = mergedCount > 0 ? scratch.mergedNotes.data() : nullptr;
      }

      void AudioGraphEngine::notesFor(const Piece& piece,
                                      bool hasNoteCable,
                                      PlanRange sources,
                                      int limit,
                                      const WasmNoteEvent*& notes,
                                      int& count)
      {
         notes = nullptr;
         count = 0;
         if (hasNoteCable)
         {
            mergeNotes(piece, sources, limit, notes, count);
         }
         else if (mMidiNoteCount > 0 && piece.eventFrom == 0)
         {
            // No Note cable: the module plays the performance (QWERTY / MIDI in), at the piece start.
            notes = mScratch->midiNoteScratch.data();
            count = mMidiNoteCount;
         }
      }

      void AudioGraphEngine::OpenNotes::follow(const WasmNoteEvent& event, int port)
      {
         if (isExpressionEvent(event) || isPitchBendEvent(event))
            return;
         int index = 0;
         while (index < count && (notes[index].pitch != event.pitch || notes[index].noteId != event.noteId ||
                                  notes[index].channel != event.channel || notes[index].port != port))
            ++index;
         if (event.isNoteOn && index < kMaxNotes)
         {
            notes[index] = { event.noteId, static_cast<int16_t>(event.pitch), static_cast<int8_t>(event.channel),
                             static_cast<int8_t>(port) };
            count = std::max(count, index + 1);
         }
         else if (!event.isNoteOn && index < count)
         {
            notes[index] = notes[--count];
         }
      }

      void AudioGraphEngine::OpenNotes::orphanAll()
      {
         for (int i = 0; i < count; ++i)
            notes[i].orphaned = true;
      }

      int AudioGraphEngine::OpenNotes::endOrphans(WasmNoteEvent* out, int room, double beat)
      {
         int ended = 0;
         for (int i = 0; i < count && ended < room;)
         {
            if (!notes[i].orphaned)
            {
               ++i;
               continue;
            }
            WasmNoteEvent& off = out[ended++];
            off = WasmNoteEvent{};
            off.pitch = notes[i].pitch;
            off.channel = notes[i].channel;
            off.outputPort = notes[i].port;
            off.noteId = notes[i].noteId;
            off.timeBeats = beat;
            notes[i] = notes[--count];
         }
         return ended;
      }

      AudioGraphEngine::EmitterNotes* AudioGraphEngine::emitterNotes(int nodeIndex, int moduleId)
      {
         if (static_cast<size_t>(nodeIndex) >= mNodeRuntime.size())
            return nullptr;
         const NodeRuntime& runtime = mNodeRuntime[static_cast<size_t>(nodeIndex)];
         return runtime.moduleId == moduleId ? runtime.emitterNotes : nullptr;
      }

      void AudioGraphEngine::followInputNotes(const Piece& piece,
                                              EmitterNotes& open,
                                              uint32_t sourceKey,
                                              const WasmNoteEvent*& notes,
                                              int& count)
      {
         if (sourceKey != open.inputKey)
         {
            open.inputKey = sourceKey;
            open.input.orphanAll();
         }
         // What does not fit beside this piece's own notes goes out with the next.
         auto& merged = mScratch->endedNotes;
         const int ended = open.input.endOrphans(merged.data(), kMaxNoteEventsPerBlock - count, piece.beatStart);
         for (int n = 0; n < count; ++n)
            open.input.follow(notes[n], 0);
         if (ended == 0)
            return;
         std::copy_n(notes, count, merged.begin() + ended);
         notes = merged.data();
         count += ended;
      }

      void AudioGraphEngine::followOutputNotes(const Piece& piece, EmitterNotes& open, WasmNoteEvent* emitted, int& count)
      {
         auto& endings = mScratch->endedNotes;
         const int ended = open.output.endOrphans(endings.data(), kMaxNoteEventsPerBlock - count, piece.beatStart);
         for (int n = 0; n < count; ++n)
            open.output.follow(emitted[n], emitted[n].outputPort);
         if (ended == 0)
            return;
         std::copy_backward(emitted, emitted + count, emitted + count + ended);
         std::copy_n(endings.data(), ended, emitted);
         count += ended;
      }

      void AudioGraphEngine::runPulseSources(const Piece& whole, const Piece& piece, bool feeders)
      {
         const AudioGraphSnapshot& graph = piece.graph;
         const AudioProcessPlan& plan = piece.plan;
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (int pulseSlot = 0; pulseSlot < piece.pulseSourceCount; ++pulseSlot)
         {
            const int pulseNodeIndex = plan.pulseSourceNodeIndices[static_cast<size_t>(pulseSlot)];
            const bool feedsScenes = pulseSlot < static_cast<int>(plan.pulseSourcePlans.size()) &&
                                     plan.pulseSourcePlans[static_cast<size_t>(pulseSlot)].feedsScenes;
            if (feedsScenes != feeders)
               continue;
            if (pulseNodeIndex < 0 || static_cast<size_t>(pulseNodeIndex) >= graph.nodes.size())
               continue;
            const auto& node = graph.nodes[static_cast<size_t>(pulseNodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            void* state = nullptr;
            if (!adapter || !preparedState(pulseNodeIndex, node, state))
               continue;
            const WasmPulseEvent* upstreamPulses = nullptr;
            int upstreamPulseCount = 0;
            if (pulseSlot < static_cast<int>(plan.pulseSourcePlans.size()))
            {
               // Pulse processors (clock divider) read the sources upstream of them.
               const EventSourcePlan& sourcePlan = plan.pulseSourcePlans[static_cast<size_t>(pulseSlot)];
               mergePulses(piece, sourcePlan.pulseSources, pulseSlot, upstreamPulses, upstreamPulseCount);
            }

            int& pulseCount = mPulseSourceCounts[static_cast<size_t>(pulseSlot)];
            pulseCount = 0;
            adapter->emitPulsesForBeatRange(state,
                                            paramsForPiece(piece, pulseNodeIndex, node, *adapter, nullptr),
                                            piece.beatStart,
                                            piece.beatEnd,
                                            pulseSourceEvents(pulseSlot),
                                            kMaxNoteEventsPerBlock,
                                            pulseCount,
                                            upstreamPulses,
                                            upstreamPulseCount);
            if (mTailMode)
               pulseCount = 0;
            stampPulseFrames(whole, piece, pulseSourceEvents(pulseSlot), pulseCount);
            if (signalsWatched() && pulseCount > 0)
               captureSignalPulses(pulseNodeIndex, node.id, pulseCount);
         }
      }

      void AudioGraphEngine::runNoteSources(const Piece& whole, const Piece& piece, bool feeders)
      {
         const AudioGraphSnapshot& graph = piece.graph;
         const AudioProcessPlan& plan = piece.plan;
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (int seqSlot = 0; seqSlot < piece.noteSourceCount; ++seqSlot)
         {
            const EventSourcePlan& sourcePlan = plan.noteSourcePlans[static_cast<size_t>(seqSlot)];
            if (sourcePlan.feedsScenes != feeders)
               continue;
            if (sourcePlan.nodeIndex < 0 || static_cast<size_t>(sourcePlan.nodeIndex) >= graph.nodes.size())
               continue;
            const auto& node = graph.nodes[static_cast<size_t>(sourcePlan.nodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            void* state = nullptr;
            if (!adapter || !preparedState(sourcePlan.nodeIndex, node, state))
               continue;

            WasmNoteEvent* emitted = noteSourceEvents(seqSlot);
            int& noteCount = mNoteSourceCounts[static_cast<size_t>(seqSlot)];
            noteCount = 0;
            EmitterNotes* open = emitterNotes(sourcePlan.nodeIndex, node.id);

            if (sourcePlan.isProcessor)
            {
               // Upstream emitters ran earlier this piece (plan order).
               WasmNoteProcessBlock block;
               block.beatStart = piece.beatStart;
               block.beatEnd = piece.beatEnd;
               block.bpm = piece.bpm;
               block.sampleRate = piece.sampleRate;
               block.numSamples = piece.numSamples;
               block.hasNoteCable = sourcePlan.hasNoteCable;
               block.scale = &graph.musicScale;
               block.moduleId = node.id;
               block.capture = &mScratch->clipCapture;
               block.liveInput = mLiveInput;
               notesFor(piece, sourcePlan.hasNoteCable, sourcePlan.noteSources, seqSlot, block.notes, block.noteCount);
               if (open)
                  followInputNotes(piece, *open, sourcePlan.noteSourceKey, block.notes, block.noteCount);
               adapter->processNotes(state, paramsForPiece(piece, sourcePlan.nodeIndex, node, *adapter, nullptr), block,
                                     emitted, kMaxNoteEventsPerBlock, noteCount);
            }
            else
            {
               const WasmPulseEvent* sourcePulses = nullptr;
               int sourcePulseCount = 0;
               if (sourcePlan.hasPulseCable)
               {
                  mergePulses(piece, sourcePlan.pulseSources, piece.pulseSourceCount, sourcePulses, sourcePulseCount);
                  // Non-null with no pulses still says a cable is there.
                  if (!sourcePulses)
                     sourcePulses = mScratch->mergedPulses.data();
               }

               adapter->emitNotesForBeatRange(state,
                                              paramsForPiece(piece, sourcePlan.nodeIndex, node, *adapter, nullptr),
                                              piece.beatStart,
                                              piece.beatEnd,
                                              emitted,
                                              kMaxNoteEventsPerBlock,
                                              noteCount,
                                              sourcePulses,
                                              sourcePulseCount);
            }

            if (mTailMode)
            {
               // Note-offs, bends and expression still go through; nothing new starts.
               auto startsNote = [](const WasmNoteEvent& note)
               {
                  return note.isNoteOn && note.velocity > 0.0f && !isExpressionEvent(note) && !isPitchBendEvent(note);
               };
               noteCount = static_cast<int>(std::remove_if(emitted, emitted + noteCount, startsNote) - emitted);
            }

            if (adapter->quantizesNotesToScale())
               quantizeNotes(graph, emitted, noteCount);
            if (open)
               followOutputNotes(piece, *open, emitted, noteCount);
            stampNoteFrames(whole, piece, emitted, noteCount);
            if (adapter->tapKind() == WasmTapKind::Notes)
               captureNoteTap(sourcePlan.nodeIndex, node.id, emitted, noteCount);
            else if (adapter->tapKind() == WasmTapKind::Data)
            {
               if (ModuleTap* tap = tapFor(sourcePlan.nodeIndex, node.id))
                  adapter->writeTapData(state, liveParamsFor(graph, node), tap->data);
            }
            if (signalsWatched() && signalHeadOf(sourcePlan.nodeIndex, node.id) >= 0)
            {
               captureSignalNotes(sourcePlan.nodeIndex, node.id, emitted, noteCount);
               captureSignalPhase(sourcePlan.nodeIndex, node.id,
                                  adapter->tapPhase(state, liveParamsFor(graph, node), piece.beatEnd));
            }
            if (sourcePlan.reportsToMidiOut)
               pushMidiOut(emitted, noteCount, node.id);
         }
      }

      int AudioGraphEngine::drainClipRecords(ClipRecord* dst, int maxRecords)
      {
         return dst && maxRecords > 0 ? mScratch->clipCapture.drain(dst, maxRecords) : 0;
      }

      void AudioGraphEngine::endClipCaptures()
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& slot : mRuntimeSlots)
         {
            const WasmModuleAdapter* adapter = slot.data ? registry.adapterAt(slot.typeIndex) : nullptr;
            if (adapter)
               adapter->endCapture(slot.data, slot.moduleId, mScratch->clipCapture);
         }
      }

      void AudioGraphEngine::setMidiOutCapture(bool enabled)
      {
         mMidiOutCapture.store(enabled, std::memory_order_relaxed);
         if (!enabled)
         {
            // Queued notes belong to a port the user no longer wants; held bits would flush stale offs.
            mMidiOutReadIndex.store(mMidiOutWriteIndex.load(std::memory_order_relaxed), std::memory_order_relaxed);
            mScratch->midiOutHeld.fill(0);
         }
      }

      int AudioGraphEngine::drainMidiOut(MidiOutNote* dst, int maxNotes)
      {
         if (!dst || maxNotes <= 0)
            return 0;
         int count = 0;
         while (count < maxNotes)
         {
            const uint32_t read = mMidiOutReadIndex.load(std::memory_order_relaxed);
            if (read == mMidiOutWriteIndex.load(std::memory_order_acquire))
               break;
            dst[count++] = mScratch->midiOutRing[read];
            mMidiOutReadIndex.store((read + 1) % kMidiOutRingCapacity, std::memory_order_release);
         }
         return count;
      }

      void AudioGraphEngine::pushMidiOut(const WasmNoteEvent* notes, int count, int moduleId)
      {
         if (!notes || count <= 0 || !mMidiOutCapture.load(std::memory_order_relaxed))
            return;
         for (int i = 0; i < count; ++i)
         {
            const WasmNoteEvent& note = notes[i];
            const bool expression = isExpressionEvent(note);
            // Graph bends (pitchbender) stay inside the patch; MIDI out carries the performance only.
            if (note.pitch < 0 || note.pitch > 127 || isPitchBendEvent(note))
               continue;
            const uint32_t write = mMidiOutWriteIndex.load(std::memory_order_relaxed);
            const uint32_t nextWrite = (write + 1) % kMidiOutRingCapacity;
            if (nextWrite == mMidiOutReadIndex.load(std::memory_order_acquire))
            {
               // Full: keep the held bit as it was, so a dropped note-off is still flushed on stop.
               mMidiOutDropCount.fetch_add(1, std::memory_order_relaxed);
               continue;
            }
            if (!expression && note.noteId != 0)
            {
               auto& gestures = mScratch->midiOutGestures;
               int index = 0;
               while (index < mMidiOutGestureCount && (gestures[static_cast<size_t>(index)].noteId != note.noteId ||
                                                       gestures[static_cast<size_t>(index)].pitch != note.pitch))
                  ++index;
               if (note.isNoteOn && index == kMaxMidiOutGestureNotes)
               {
                  mMidiOutDropCount.fetch_add(1, std::memory_order_relaxed); // a stop could not release it
                  continue;
               }
               if (note.isNoteOn)
               {
                  gestures[static_cast<size_t>(index)] = { note.noteId, note.pitch, note.channel & 0x0f, moduleId };
                  mMidiOutGestureCount = std::max(mMidiOutGestureCount, index + 1);
               }
               else if (index < mMidiOutGestureCount)
               {
                  gestures[static_cast<size_t>(index)] = gestures[static_cast<size_t>(--mMidiOutGestureCount)];
               }
            }
            else if (!expression)
            {
               const int channel = note.channel & 0x0f;
               const uint16_t channelBit = static_cast<uint16_t>(1u << channel);
               uint16_t& held = mScratch->midiOutHeld[static_cast<size_t>(note.pitch)];
               if (note.isNoteOn)
               {
                  held = static_cast<uint16_t>(held | channelBit);
                  mScratch->midiOutOwner[static_cast<size_t>(note.pitch * 16 + channel)] = moduleId;
               }
               else
                  held = static_cast<uint16_t>(held & ~channelBit);
            }
            mScratch->midiOutRing[write] = { note.pitch, note.velocity, note.isNoteOn, note.channel & 0x0f,
                                             note.noteId, note.expression, expression };
            mMidiOutWriteIndex.store(nextWrite, std::memory_order_release);
         }
      }

      void AudioGraphEngine::flushMidiOutHeld()
      {
         if (!mMidiOutCapture.load(std::memory_order_relaxed))
            return;
         for (int pitch = 0; pitch < 128; ++pitch)
         {
            for (int channel = 0; channel < 16; ++channel)
            {
               if ((mScratch->midiOutHeld[static_cast<size_t>(pitch)] & (1u << channel)) == 0)
                  continue;
               endMidiOutNote({ 0, pitch, channel });
            }
         }
         // From the end: a released note's place is taken by the last one.
         for (int i = mMidiOutGestureCount - 1; i >= 0; --i)
            endMidiOutNote(mScratch->midiOutGestures[static_cast<size_t>(i)]);
      }

      void AudioGraphEngine::endMidiOutNote(const MidiOutGestureNote& note)
      {
         WasmNoteEvent off;
         off.pitch = note.pitch;
         off.velocity = 0.0f;
         off.isNoteOn = false;
         off.channel = note.channel;
         off.noteId = note.noteId;
         pushMidiOut(&off, 1);
      }

      void AudioGraphEngine::releaseOrphanedMidiOut(const AudioGraphSnapshot& graph)
      {
         if (!mMidiOutCapture.load(std::memory_order_relaxed))
            return;
         const AudioProcessPlan& plan = graph.processPlan;
         const auto playsOut = [&graph, &plan](int moduleId)
         {
            if (moduleId < 0)
               return !plan.performanceNotesProcessed;
            return std::any_of(plan.noteSourcePlans.begin(), plan.noteSourcePlans.end(),
                               [&graph, moduleId](const EventSourcePlan& source)
                               {
                                  return source.reportsToMidiOut && source.nodeIndex >= 0 &&
                                         graph.nodes[static_cast<size_t>(source.nodeIndex)].id == moduleId;
                               });
         };
         for (int pitch = 0; pitch < 128; ++pitch)
         {
            const uint16_t held = mScratch->midiOutHeld[static_cast<size_t>(pitch)];
            for (int channel = 0; held != 0 && channel < 16; ++channel)
            {
               if ((held & (1u << channel)) != 0 &&
                   !playsOut(mScratch->midiOutOwner[static_cast<size_t>(pitch * 16 + channel)]))
                  endMidiOutNote({ 0, pitch, channel });
            }
         }
         for (int i = mMidiOutGestureCount - 1; i >= 0; --i)
         {
            const MidiOutGestureNote note = mScratch->midiOutGestures[static_cast<size_t>(i)];
            if (!playsOut(note.moduleId))
               endMidiOutNote(note);
         }
      }

   } // namespace wasm
} // namespace bespoke
