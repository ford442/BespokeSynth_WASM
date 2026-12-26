/**
 * BespokeSynth WASM - Audio graph processor: snapshots modules (recalls, morphs, the XY pad)
 *
 * A snapshots module holds control values in slots (AudioGraphSnapshot::sceneBanks). Recalling a
 * slot takes those controls over: each keeps a `base`, the value the patch or the user gave it, and
 * plays `current` instead, written into the live params the modules read. Stopping the transport
 * gives every control its base back, so a patch starts the same way every time it plays.
 *
 * Recalls and choices change on the frame they fall on: processPiece cuts the piece there and the
 * emitters after it start over with the new values. Glides move on the control grid
 * (kControlPeriodFrames): a value is worked out at each grid boundary and an audio-rate control
 * ramps to it sample by sample. Both follow from beats and frames alone, so an export renders
 * exactly what was heard.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include "BespokeWasm/NoteScheduling.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      namespace
      {
         float shapeProgress(uint8_t curve, float p)
         {
            switch (static_cast<MorphCurve>(curve))
            {
               case MorphCurve::EaseIn:
                  return p * p;
               case MorphCurve::EaseOut:
                  return 1.0f - (1.0f - p) * (1.0f - p);
               case MorphCurve::Smooth:
                  return p * p * (3.0f - 2.0f * p);
               default:
                  return p;
            }
         }

         float morphValue(const ParamDescriptor& param, float from, float to, float amount)
         {
            if (from == to || amount >= 1.0f)
               return to;
            if (param.morphsInLogSpace() && from > 0.0f && to > 0.0f)
               return from * std::exp2(amount * std::log2(to / from));
            return from + (to - from) * amount;
         }

         /** The slot's value for target `index` of `bank`; NaN when it holds none. */
         float sceneValue(const AudioGraphSnapshot& graph, size_t bank, uint32_t index, int slot)
         {
            return graph.sceneValues[static_cast<size_t>(graph.sceneBanks[bank].valueBegin) +
                                     static_cast<size_t>(index) * kMaxSceneSlots + static_cast<size_t>(slot)];
         }

         double beatsPerFrame(float bpm, float sampleRate)
         {
            return static_cast<double>(bpm) / (static_cast<double>(sampleRate) * 60.0);
         }
      }

      // --- Lifecycle ---------------------------------------------------------------------------

      void AudioGraphEngine::prepareScenes(const AudioGraphSnapshot& graph)
      {
         std::vector<SceneBankState> banks;
         std::vector<SceneTargetState> targets;
         banks.reserve(graph.sceneBanks.size());
         targets.reserve(graph.sceneTargets.size());
         for (const SceneBank& source : graph.sceneBanks)
         {
            // A bank that was here before carries on, and so does every control it still has.
            const auto old = std::find_if(mSceneBanks.begin(), mSceneBanks.end(), [&source](const SceneBankState& bank)
                                          {
                                             return bank.moduleId == source.moduleId;
                                          });
            SceneBankState bank = old != mSceneBanks.end() ? *old : SceneBankState{};
            bank.moduleId = source.moduleId;
            bank.begin = static_cast<uint32_t>(targets.size());
            bank.count = 0;
            for (uint32_t i = 0; i < source.targets.count; ++i)
            {
               const SceneTarget id = graph.sceneTargets[source.targets.begin + i];
               const SceneTargetState* known = old != mSceneBanks.end() ? sceneTargetOf(*old, id) : nullptr;
               SceneTargetState target = known ? *known : SceneTargetState{};
               target.id = id;
               targets.push_back(target);
               ++bank.count;
            }
            banks.push_back(bank);
         }
         mSceneBanks = std::move(banks);
         mSceneTargets = std::move(targets);
         mSceneMoving.clear();
         mSceneMoving.reserve(mSceneTargets.size());
         mSceneSpanDue = true;
         growTo(mScratch->pieceRamps, static_cast<size_t>(kMaxParamSmoothers) + mSceneTargets.size());
         mScenesReady = false; // until the graph they were made for is adopted
      }

      void AudioGraphEngine::adoptScenes(const AudioGraphSnapshot& graph, bool paramsReset)
      {
         mScenesReady = false;
         if (graph.sceneBanks.size() != mSceneBanks.size() || graph.sceneTargets.size() != mSceneTargets.size() ||
             graph.processPlan.sceneSources.size() != mSceneBanks.size())
            return; // not the prepared graph
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            if (graph.sceneBanks[b].moduleId != mSceneBanks[b].moduleId || graph.sceneBanks[b].targets.count != mSceneBanks[b].count ||
                graph.sceneBanks[b].targets.begin != mSceneBanks[b].begin)
               return;
            mSceneBanks[b].nodeIndex = graph.sceneBanks[b].nodeIndex;
         }
         auto& registry = WasmModuleAdapterRegistry::instance();
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         for (size_t t = 0; t < mSceneTargets.size(); ++t)
         {
            SceneTargetState& target = mSceneTargets[t];
            const SceneTarget& id = graph.sceneTargets[t];
            if (id.moduleId != target.id.moduleId || id.paramId != target.id.paramId)
               return;
            target.param = nullptr;
            target.nodeIndex = id.moduleId >= 0 && static_cast<size_t>(id.moduleId) < byModule.size()
                               ? byModule[static_cast<size_t>(id.moduleId)]
                               : -1;
            if (target.nodeIndex < 0)
               continue;
            const AudioGraphNode& node = graph.nodes[static_cast<size_t>(target.nodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            const ParamTable table = adapter ? adapter->paramTable() : ParamTable{};
            if (id.paramId >= table.size() || !table[id.paramId].isSceneParam() ||
                table[id.paramId].offset + sizeof(float) > node.paramSize ||
                static_cast<size_t>(node.paramOffset) + node.paramSize > mLiveParams.size())
               continue;
            target.param = &table[id.paramId];
            target.liveOffset = node.paramOffset + target.param->offset;
         }
         mScenesReady = true;
         if (!paramsReset)
            return;
         // The new params are the controls' own values; what a module holds plays on over them.
         int touched = -1;
         for (SceneTargetState& target : mSceneTargets)
         {
            if (target.mode == SceneMode::Free || !target.param)
               continue;
            target.base = readParam(mLiveParams.data() + (target.liveOffset - target.param->offset), *target.param);
            if (touched != target.nodeIndex)
               finalizeSceneNode(graph, touched);
            touched = target.nodeIndex;
            writeSceneValue(target, target.current);
         }
         finalizeSceneNode(graph, touched);
      }

      void AudioGraphEngine::forgetScenes()
      {
         mSceneBanks.clear();
         mSceneTargets.clear();
         mSceneMoving.clear();
         mSceneEventCount = 0;
         mScenesReady = false;
         mScenesStarting = true;
      }

      void AudioGraphEngine::releaseScenes(const AudioGraphSnapshot& graph)
      {
         if (mScenesStarting)
            return; // nothing played since the last time
         int touched = -1;
         for (SceneTargetState& target : mSceneTargets)
         {
            const bool held = target.mode != SceneMode::Free;
            target.mode = SceneMode::Free;
            target.userTouched = false;
            if (!held || !mScenesReady || !target.param)
               continue;
            if (touched != target.nodeIndex)
               finalizeSceneNode(graph, touched);
            touched = target.nodeIndex;
            writeSceneValue(target, target.base);
         }
         finalizeSceneNode(graph, touched);
         for (SceneBankState& bank : mSceneBanks)
         {
            bank.padOn = false;
            bank.moving = false;
            bank.switchPending = false;
            bank.active = bank.position = bank.requested = bank.pending = -1;
            bank.morphBeats = 0.0;
         }
         mSceneMoving.clear();
         mSceneSpanDue = true;
         mScenesStarting = true;
      }

      // --- Control changes ---------------------------------------------------------------------

      AudioGraphEngine::SceneTargetState* AudioGraphEngine::sceneTargetOf(const SceneBankState& bank, const SceneTarget& id)
      {
         const auto begin = mSceneTargets.begin() + static_cast<std::ptrdiff_t>(bank.begin);
         const auto end = begin + static_cast<std::ptrdiff_t>(bank.count);
         const auto found = std::lower_bound(begin, end, id, [](const SceneTargetState& target, const SceneTarget& key)
                                             {
                                                return sceneTargetBefore(target.id, key);
                                             });
         return found != end && found->id.moduleId == id.moduleId && found->id.paramId == id.paramId ? &*found : nullptr;
      }

      bool AudioGraphEngine::applySceneParamChange(const ParamChange& change, float value, bool live)
      {
         for (SceneBankState& bank : mSceneBanks)
         {
            SceneTargetState* target = sceneTargetOf(bank, { change.moduleId, change.paramId, 0 });
            if (!target || target->mode == SceneMode::Free)
               continue;
            target->base = value;
            if (!live)
               return true; // an older change over a new snapshot: the module still holds the control
            // The user wins: the control is theirs until the next recall that has a value for it.
            target->mode = SceneMode::Free;
            target->userTouched = bank.requested >= 0 || (bank.pending >= 0 && bank.pendingFromUi);
         }
         return false;
      }

      void AudioGraphEngine::applySceneRecall(const AudioGraphSnapshot& graph, const ParamChange& change, bool live, bool stale)
      {
         const int slot = static_cast<int>(change.value);
         if (!mScenesReady || slot < 0 || slot >= kMaxSceneSlots)
            return;
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            SceneBankState& bank = mSceneBanks[b];
            if (bank.moduleId != change.moduleId)
               continue;
            // Every control now has the slot's value as its own (kSceneRecallParam), but plays what it
            // did until the recall takes it there.
            int touched = -1;
            for (uint32_t i = 0; i < bank.count && !stale; ++i)
            {
               SceneTargetState& target = mSceneTargets[bank.begin + i];
               const float value = sceneValue(graph, b, i, slot);
               if (std::isnan(value) || !target.param)
                  continue;
               if (live && mLivePlaying)
               {
                  takeSceneTarget(bank, target);
                  if (target.mode == SceneMode::Free)
                     target.mode = SceneMode::Held;
                  target.base = value;
                  target.userTouched = false;
                  continue;
               }
               if (applySceneParamChange({ target.id.moduleId, target.id.paramId, value, change.seq }, value, false))
                  continue;
               for (ParamSmoother& smoother : mScratch->smoothers)
                  smoother.active = smoother.active && smoother.liveOffset != target.liveOffset;
               if (touched != target.nodeIndex)
                  finalizeSceneNode(graph, touched);
               touched = target.nodeIndex;
               writeSceneValue(target, value);
            }
            finalizeSceneNode(graph, touched);
            if (live && mLivePlaying)
               bank.requested = slot;
            return;
         }
      }

      // --- Recalls -----------------------------------------------------------------------------

      void AudioGraphEngine::addSceneEvent(const SceneEvent& event)
      {
         if (mSceneEventCount >= kMaxSceneEvents)
            return;
         auto& events = mScratch->sceneEvents;
         int at = mSceneEventCount++;
         while (at > 0 && events[static_cast<size_t>(at - 1)].frame > event.frame)
         {
            events[static_cast<size_t>(at)] = events[static_cast<size_t>(at - 1)];
            --at;
         }
         events[static_cast<size_t>(at)] = event;
      }

      void AudioGraphEngine::beginScenePiece(const Piece& piece)
      {
         mSceneEventCount = 0;
         mSceneEventNext = 0;
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            SceneBankState& bank = mSceneBanks[b];
            const AudioGraphNode& node = piece.graph.nodes[static_cast<size_t>(bank.nodeIndex)];
            const WasmModuleAdapter* adapter = registry.adapterAt(node.typeIndex);
            const void* params = adapter && node.paramSize == sizeof(SnapshotsParams)
                                 ? paramsForPiece(piece, bank.nodeIndex, node, *adapter, nullptr)
                                 : nullptr;
            if (!params)
               continue;
            const SnapshotsParams previous = bank.settings;
            std::memcpy(&bank.settings, params, sizeof(SnapshotsParams));

            const bool cornersMoved = !std::equal(std::begin(previous.corner), std::end(previous.corner),
                                                  std::begin(bank.settings.corner));
            if (bank.settings.pad && (!bank.padOn || cornersMoved))
               startPad(piece, b, mScenesStarting);
            else if (!bank.settings.pad && bank.padOn)
               stopPad(piece, bank);

            if (bank.requested >= 0)
               addSceneEvent({ 0, piece.beatStart, static_cast<int>(b), bank.requested, true });
            bank.requested = -1;
            // No Note cable: the keys being played recall slots, on the channel the module listens to.
            for (int i = 0; i < mMidiNoteCount && bank.settings.midi != 0 && !piece.plan.sceneSources[b].hasNoteCable; ++i)
            {
               const WasmNoteEvent& note = mScratch->midiNoteScratch[static_cast<size_t>(i)];
               if (bank.settings.midi == 1 || note.channel == bank.settings.midi - 2)
                  addSceneNote(static_cast<int>(b), note);
            }
         }
         mScenesStarting = false;
      }

      void AudioGraphEngine::addSceneNote(int bank, const WasmNoteEvent& note)
      {
         const int slot = note.pitch - mSceneBanks[static_cast<size_t>(bank)].settings.baseNote;
         if (isNoteEvent(note) && note.isNoteOn && note.velocity > 0.0f && slot >= 0 && slot < kMaxSceneSlots)
            addSceneEvent({ note.frameOffset, note.timeBeats, bank, slot, false });
      }

      void AudioGraphEngine::collectSceneEvents(const Piece& piece)
      {
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            const SceneSourcePlan& sources = piece.plan.sceneSources[b];
            if (sources.hasNoteCable)
            {
               const WasmNoteEvent* notes = nullptr;
               int count = 0;
               mergeNotes(piece, sources.noteSources, piece.noteSourceCount, notes, count);
               for (int i = 0; i < count; ++i)
                  addSceneNote(static_cast<int>(b), notes[i]);
            }
            if (sources.hasPulseCable)
            {
               const WasmPulseEvent* pulses = nullptr;
               int count = 0;
               mergePulses(piece, sources.pulseSources, piece.pulseSourceCount, pulses, count);
               for (int i = 0; i < count; ++i)
                  addSceneEvent({ pulses[i].frameOffset, pulses[i].timeBeats, static_cast<int>(b), -1, false });
            }
         }
      }

      void AudioGraphEngine::runSceneEvents(const Piece& piece, int frame, double beat)
      {
         auto due = [&piece, frame](double at)
         {
            return at < piece.beatEnd && frameOfBeat(piece.beatStart, piece.beatEnd, piece.numSamples, at) <= frame;
         };
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            SceneBankState& bank = mSceneBanks[b];
            if (bank.switchPending && due(bank.switchBeat))
               switchSceneTargets(piece.graph, bank);
            if (bank.pending >= 0 && due(bank.pendingBeat))
               startScene(piece, b, bank.pending, bank.pendingBeat);
         }
         while (mSceneEventNext < mSceneEventCount &&
                mScratch->sceneEvents[static_cast<size_t>(mSceneEventNext)].frame <= frame)
         {
            const SceneEvent event = mScratch->sceneEvents[static_cast<size_t>(mSceneEventNext++)];
            requestScene(piece, event, event.beat >= 0.0 ? event.beat : beat);
         }
      }

      int AudioGraphEngine::nextSceneFrame(const Piece& piece, int frame, double& beat) const
      {
         int next = piece.numSamples;
         auto consider = [&](int at, double atBeat)
         {
            if (at <= frame || at > next || at >= piece.numSamples || (at == next && atBeat >= beat))
               return;
            next = at;
            beat = atBeat;
         };
         beat = piece.beatEnd;
         if (mSceneEventNext < mSceneEventCount)
         {
            const SceneEvent& event = mScratch->sceneEvents[static_cast<size_t>(mSceneEventNext)];
            const double at = piece.beatStart + event.frame * beatsPerFrame(piece.bpm, piece.sampleRate);
            consider(event.frame, event.beat > piece.beatStart && event.beat < at ? event.beat : at);
         }
         auto considerBeat = [&](double at)
         {
            if (at < piece.beatEnd)
               consider(frameOfBeat(piece.beatStart, piece.beatEnd, piece.numSamples, at), at);
         };
         for (const SceneBankState& bank : mSceneBanks)
         {
            if (bank.pending >= 0)
               considerBeat(bank.pendingBeat);
            if (bank.switchPending)
               considerBeat(bank.switchBeat);
         }
         return next;
      }

      void AudioGraphEngine::requestScene(const Piece& piece, const SceneEvent& event, double beat)
      {
         SceneBankState& bank = mSceneBanks[static_cast<size_t>(event.bank)];
         if (bank.padOn)
            return; // the pad is in charge
         const uint32_t filled = piece.graph.sceneBanks[static_cast<size_t>(event.bank)].filledSlots;
         int slot = event.slot;
         if (slot < 0)
         {
            // A pulse: the next slot with something in it, round and round.
            slot = bank.pending >= 0 ? bank.pending : bank.position;
            for (int step = 0; step < kMaxSceneSlots; ++step)
            {
               slot = (slot + 1) % kMaxSceneSlots;
               if ((filled & (1u << slot)) != 0)
                  break;
            }
         }
         if ((filled & (1u << slot)) == 0)
            return;
         bank.pendingFromUi = event.fromUi;
         const auto quantize = static_cast<SceneQuantize>(bank.settings.quantize);
         if (quantize != SceneQuantize::Now)
         {
            const double grid = quantize == SceneQuantize::Bar ? kBeatsPerMeasure : 1.0;
            // A recall that is itself on the line (a sequencer's) goes now, not a bar later.
            const double tolerance = 1.5 * beatsPerFrame(piece.bpm, piece.sampleRate);
            const double line = std::ceil((beat - tolerance) / grid) * grid;
            if (line > beat + tolerance)
            {
               bank.pending = slot;
               bank.pendingBeat = line;
               return;
            }
         }
         startScene(piece, static_cast<size_t>(event.bank), slot, beat);
      }

      void AudioGraphEngine::startScene(const Piece& piece, size_t bankIndex, int slot, double beat)
      {
         SceneBankState& bank = mSceneBanks[bankIndex];
         int touched = -1;
         for (uint32_t i = 0; i < bank.count; ++i)
         {
            SceneTargetState& target = mSceneTargets[bank.begin + i];
            const bool skip = target.userTouched && bank.pendingFromUi;
            target.userTouched = false;
            const float value = sceneValue(piece.graph, bankIndex, i, slot);
            if (skip || std::isnan(value) || !target.param)
               continue;
            takeSceneTarget(bank, target);
            if (touched != target.nodeIndex)
               finalizeSceneNode(piece.graph, touched);
            touched = target.nodeIndex;
            setSceneTargetGoal(piece, bank, target, value, false);
         }
         finalizeSceneNode(piece.graph, touched);
         bank.active = bank.position = slot;
         bank.pending = -1;
         bank.pendingFromUi = false;
         bank.morphStart = beat;
         bank.morphBeats = morphBeats(piece, bank);
         bank.switchBeat = beat + bank.morphBeats * static_cast<double>(bank.settings.switchAt);
      }

      double AudioGraphEngine::morphBeats(const Piece& piece, const SceneBankState& bank)
      {
         return bank.settings.units == 1 ? static_cast<double>(bank.settings.beats)
                                         : static_cast<double>(bank.settings.ms) * static_cast<double>(piece.bpm) / 60000.0;
      }

      void AudioGraphEngine::takeSceneTarget(const SceneBankState& bank, SceneTargetState& target)
      {
         if (target.mode != SceneMode::Free)
            return;
         // Another snapshots module may hold the control: the last recall wins.
         for (const SceneBankState& other : mSceneBanks)
         {
            if (&other == &bank)
               continue;
            SceneTargetState* held = sceneTargetOf(other, target.id);
            if (!held || held->mode == SceneMode::Free)
               continue;
            target.base = held->base;
            target.current = held->current;
            held->mode = SceneMode::Free;
            return;
         }
         target.current = readParam(mLiveParams.data() + (target.liveOffset - target.param->offset), *target.param);
         target.base = target.current;
         // A change of the user's still gliding there: that is the control's own value.
         for (ParamSmoother& smoother : mScratch->smoothers)
         {
            if (!smoother.active || smoother.liveOffset != target.liveOffset)
               continue;
            target.base = smoother.target;
            smoother.active = false;
         }
      }

      void AudioGraphEngine::setSceneTargetGoal(const Piece& piece, SceneBankState& bank, SceneTargetState& target, float goal, bool toBase)
      {
         const SnapshotsParams& settings = bank.settings;
         target.goal = goal;
         target.from = target.current;
         target.progress = 0.0;
         target.toBase = toBase;
         target.curve = static_cast<uint8_t>(settings.curve);
         target.durationInBeats = settings.units == 1;
         target.duration = target.durationInBeats ? settings.beats : settings.ms;
         mSceneSpanDue = true;
         const float smoothingMs = target.param->smoothingMs;
         if (!target.param->isContinuous())
         {
            if (target.duration > 0.0f && settings.switchAt > 0.0f)
            {
               target.mode = SceneMode::Switching;
               bank.switchPending = true;
               return;
            }
         }
         else
         {
            // A level or a cutoff never jumps: it glides at least as long as a hand would move it.
            const float ms = target.durationInBeats ? target.duration * 60000.0f / piece.bpm : target.duration;
            if (ms < smoothingMs)
            {
               target.durationInBeats = false;
               target.duration = smoothingMs;
            }
            if (target.duration > 0.0f)
            {
               target.mode = SceneMode::Gliding;
               bank.moving = true;
               return;
            }
         }
         writeSceneValue(target, goal);
         target.mode = toBase ? SceneMode::Free : SceneMode::Held;
      }

      void AudioGraphEngine::switchSceneTargets(const AudioGraphSnapshot& graph, SceneBankState& bank)
      {
         bank.switchPending = false;
         int touched = -1;
         for (uint32_t i = 0; i < bank.count; ++i)
         {
            SceneTargetState& target = mSceneTargets[bank.begin + i];
            if (target.mode != SceneMode::Switching || !target.param)
               continue;
            if (touched != target.nodeIndex)
               finalizeSceneNode(graph, touched);
            touched = target.nodeIndex;
            writeSceneValue(target, target.goal);
            target.mode = target.toBase ? SceneMode::Free : SceneMode::Held;
         }
         finalizeSceneNode(graph, touched);
      }

      // --- The XY pad --------------------------------------------------------------------------

      bool AudioGraphEngine::padGoal(const AudioGraphSnapshot& graph, size_t bankIndex, uint32_t targetIndex, float& goal) const
      {
         const SceneBankState& bank = mSceneBanks[bankIndex];
         const ParamDescriptor* param = mSceneTargets[bank.begin + targetIndex].param;
         if (!param)
            return false;
         const float x = clampFloat(bank.settings.x, 0.0f, 1.0f);
         const float y = clampFloat(bank.settings.y, 0.0f, 1.0f);
         // A corner that lacks the control leaves it to the others; the floor keeps that continuous.
         constexpr float kFloor = 1.0e-6f;
         const float weights[kScenePadCorners] = { (1.0f - x) * (1.0f - y) + kFloor, x * (1.0f - y) + kFloor,
                                                   (1.0f - x) * y + kFloor, x * y + kFloor };
         float values[kScenePadCorners];
         float total = 0.0f;
         int heaviest = -1;
         bool positive = true;
         for (int c = 0; c < kScenePadCorners; ++c)
         {
            const int slot = bank.settings.corner[c] - 1;
            values[c] = slot >= 0 && slot < kMaxSceneSlots ? sceneValue(graph, bankIndex, targetIndex, slot) : NAN;
            if (std::isnan(values[c]))
               continue;
            total += weights[c];
            positive = positive && values[c] > 0.0f;
            if (heaviest < 0 || weights[c] > weights[heaviest])
               heaviest = c;
         }
         if (heaviest < 0)
            return false;
         goal = values[heaviest];
         if (!param->isContinuous())
            return true;
         const bool logarithmic = positive && param->morphsInLogSpace();
         float sum = 0.0f;
         bool same = true;
         for (int c = 0; c < kScenePadCorners; ++c)
         {
            if (std::isnan(values[c]))
               continue;
            same = same && values[c] == goal;
            sum += weights[c] / total * (logarithmic ? std::log2(values[c]) : values[c]);
         }
         if (!same)
            goal = logarithmic ? std::exp2(sum) : sum;
         return true;
      }

      void AudioGraphEngine::startPad(const Piece& piece, size_t bankIndex, bool immediately)
      {
         SceneBankState& bank = mSceneBanks[bankIndex];
         bank.padOn = true;
         bank.pending = -1;
         int touched = -1;
         for (uint32_t i = 0; i < bank.count; ++i)
         {
            SceneTargetState& target = mSceneTargets[bank.begin + i];
            float goal = 0.0f;
            if (!padGoal(piece.graph, bankIndex, i, goal))
               continue;
            takeSceneTarget(bank, target);
            if (touched != target.nodeIndex)
               finalizeSceneNode(piece.graph, touched);
            touched = target.nodeIndex;
            setSceneTargetGoal(piece, bank, target, goal, false);
            target.mode = SceneMode::Pad;
            if (immediately || target.duration <= 0.0f)
            {
               target.progress = 1.0;
               writeSceneValue(target, goal);
            }
         }
         finalizeSceneNode(piece.graph, touched);
         bank.moving = true;
      }

      void AudioGraphEngine::stopPad(const Piece& piece, SceneBankState& bank)
      {
         bank.padOn = false;
         int touched = -1;
         for (uint32_t i = 0; i < bank.count; ++i)
         {
            SceneTargetState& target = mSceneTargets[bank.begin + i];
            if (target.mode != SceneMode::Pad)
               continue;
            target.mode = SceneMode::Held;
            // A slot was chosen instead of the pad: hold until it is recalled. Else glide back.
            if (bank.requested >= 0 || !target.param)
               continue;
            if (touched != target.nodeIndex)
               finalizeSceneNode(piece.graph, touched);
            touched = target.nodeIndex;
            setSceneTargetGoal(piece, bank, target, target.base, true);
         }
         finalizeSceneNode(piece.graph, touched);
         bank.active = -1;
         bank.switchBeat = piece.beatStart + morphBeats(piece, bank) * static_cast<double>(bank.settings.switchAt);
      }

      // --- Glides ------------------------------------------------------------------------------

      void AudioGraphEngine::writeSceneValue(SceneTargetState& target, float value)
      {
         writeParam(mLiveParams.data() + (target.liveOffset - target.param->offset), *target.param, value);
         target.current = value;
      }

      void AudioGraphEngine::finalizeSceneNode(const AudioGraphSnapshot& graph, int nodeIndex)
      {
         if (nodeIndex < 0)
            return;
         const AudioGraphNode& node = graph.nodes[static_cast<size_t>(nodeIndex)];
         if (const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex))
            adapter->finalizeParams(mLiveParams.data() + node.paramOffset);
      }

      void AudioGraphEngine::beginSceneSpan(const Piece& piece, int frames)
      {
         mSceneSpanDue = false;
         mSceneSpanLength = frames;
         mSceneSpanPos = 0;
         mSceneMoving.clear();
         const double beatStep = frames * beatsPerFrame(piece.bpm, piece.sampleRate);
         const double msStep = 1000.0 * frames / static_cast<double>(piece.sampleRate);
         for (size_t b = 0; b < mSceneBanks.size(); ++b)
         {
            SceneBankState& bank = mSceneBanks[b];
            if (!bank.moving)
               continue;
            bank.moving = bank.padOn;
            for (uint32_t i = 0; i < bank.count; ++i)
            {
               SceneTargetState& target = mSceneTargets[bank.begin + i];
               if ((target.mode != SceneMode::Gliding && target.mode != SceneMode::Pad) || !target.param)
                  continue;
               if (target.mode == SceneMode::Gliding && target.progress >= 1.0)
               {
                  target.mode = target.toBase ? SceneMode::Free : SceneMode::Held;
                  continue;
               }
               if (target.mode == SceneMode::Pad && !padGoal(piece.graph, b, i, target.goal))
                  continue; // the slots changed under it: stay put
               if (target.progress < 1.0)
               {
                  target.progress += (target.durationInBeats ? beatStep : msStep) / static_cast<double>(target.duration);
                  if (target.progress >= 1.0 - 1.0e-9)
                     target.progress = 1.0;
               }
               target.spanFrom = target.current;
               target.spanTo = target.param->isContinuous()
                               ? morphValue(*target.param, target.from, target.goal,
                                            shapeProgress(target.curve, static_cast<float>(target.progress)))
                               : target.goal;
               if (target.spanTo != target.spanFrom)
                  mSceneMoving.push_back(bank.begin + i);
               bank.moving = true;
            }
         }
      }

      void AudioGraphEngine::advanceScenes(const Piece& piece, int numSamples, int gridFrames)
      {
         if (mSceneSpanDue || mSceneSpanPos >= mSceneSpanLength)
            beginSceneSpan(piece, gridFrames);
         const int begin = mSceneSpanPos;
         const int end = std::min(mSceneSpanLength, begin + numSamples);
         mSceneSpanPos = end;
         const float length = static_cast<float>(mSceneSpanLength);
         int touched = -1;
         for (const uint32_t index : mSceneMoving)
         {
            SceneTargetState& target = mSceneTargets[index];
            if (target.mode != SceneMode::Gliding && target.mode != SceneMode::Pad)
               continue; // the user took it during the span
            const bool ramps = (target.param->flags & kParamAudioRate) != 0;
            if (!ramps && begin > 0)
               continue; // a block-rate control changes on the grid only
            if (touched != target.nodeIndex)
               finalizeSceneNode(piece.graph, touched);
            touched = target.nodeIndex;
            if (!ramps)
            {
               writeSceneValue(target, target.spanTo);
               continue;
            }
            const float from = target.current;
            const float to = end == mSceneSpanLength
                             ? target.spanTo
                             : target.spanFrom + (target.spanTo - target.spanFrom) * static_cast<float>(end) / length;
            writeSceneValue(target, to);
            if (static_cast<size_t>(mPieceRampCount) < mScratch->pieceRamps.size())
               mScratch->pieceRamps[static_cast<size_t>(mPieceRampCount++)] = { target.nodeIndex, target.param->offset, from, to };
         }
         finalizeSceneNode(piece.graph, touched);
      }

      void AudioGraphEngine::publishSceneTaps(const Piece& piece)
      {
         for (const SceneBankState& bank : mSceneBanks)
         {
            ModuleTap* tap = tapFor(bank.nodeIndex, bank.moduleId);
            if (!tap)
               continue;
            SceneTapData data;
            data.active = static_cast<uint8_t>(bank.active + 1);
            data.pending = static_cast<uint8_t>(bank.pending + 1);
            data.pad = bank.padOn ? 1 : 0;
            data.progress = bank.morphBeats > 0.0
                            ? static_cast<float>(std::clamp((piece.beatEnd - bank.morphStart) / bank.morphBeats, 0.0, 1.0))
                            : 1.0f;
            data.x = clampFloat(bank.settings.x, 0.0f, 1.0f);
            data.y = clampFloat(bank.settings.y, 0.0f, 1.0f);
            std::memcpy(tap->data, &data, sizeof(data));
         }
      }

   } // namespace wasm
} // namespace bespoke
