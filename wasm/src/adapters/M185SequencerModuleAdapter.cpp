/**
 * BespokeSynth WASM - M185 sequencer adapter implementation
 */

#include "BespokeWasm/adapters/M185SequencerModuleAdapter.h"
#include "BespokeWasm/NoteScheduling.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kIntervalNames[] = { "4", "3", "2", "1n", "2n", "4n", "4nt",
                                                    "8n", "8nt", "16n", "16nt", "32n", "64n", "none" };
         constexpr double kIntervalBeats[] = { 16.0, 12.0, 8.0, 4.0, 2.0, 1.0, 2.0 / 3.0,
                                               0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 0.0625, 0.0 };
         constexpr const char* kGateNames[] = { "repeat", "once", "hold", "rest" };
         enum Gate
         {
            kRepeat,
            kOnce,
            kHold,
            kRest
         };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "interval", .minValue = 0.0f, .maxValue = 13.0f, .defaultValue = 7.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, interval), .flags = kParamClamp, .label = "Interval", .choices = kIntervalNames },
            { .id = 1, .name = "pitch0", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 48.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[0]), .flags = kParamClamp, .label = "Pitch 1" },
            { .id = 2, .name = "pulses0", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[0]), .flags = kParamClamp, .label = "Pulses 1" },
            { .id = 3, .name = "gate0", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[0]), .flags = kParamClamp, .label = "Gate 1", .choices = kGateNames },
            { .id = 4, .name = "pitch1", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 51.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[1]), .flags = kParamClamp, .label = "Pitch 2" },
            { .id = 5, .name = "pulses1", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[1]), .flags = kParamClamp, .label = "Pulses 2" },
            { .id = 6, .name = "gate1", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[1]), .flags = kParamClamp, .label = "Gate 2", .choices = kGateNames },
            { .id = 7, .name = "pitch2", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 53.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[2]), .flags = kParamClamp, .label = "Pitch 3" },
            { .id = 8, .name = "pulses2", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[2]), .flags = kParamClamp, .label = "Pulses 3" },
            { .id = 9, .name = "gate2", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[2]), .flags = kParamClamp, .label = "Gate 3", .choices = kGateNames },
            { .id = 10, .name = "pitch3", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 55.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[3]), .flags = kParamClamp, .label = "Pitch 4" },
            { .id = 11, .name = "pulses3", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[3]), .flags = kParamClamp, .label = "Pulses 4" },
            { .id = 12, .name = "gate3", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[3]), .flags = kParamClamp, .label = "Gate 4", .choices = kGateNames },
            { .id = 13, .name = "pitch4", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 58.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[4]), .flags = kParamClamp, .label = "Pitch 5" },
            { .id = 14, .name = "pulses4", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[4]), .flags = kParamClamp, .label = "Pulses 5" },
            { .id = 15, .name = "gate4", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[4]), .flags = kParamClamp, .label = "Gate 5", .choices = kGateNames },
            { .id = 16, .name = "pitch5", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 60.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[5]), .flags = kParamClamp, .label = "Pitch 6" },
            { .id = 17, .name = "pulses5", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[5]), .flags = kParamClamp, .label = "Pulses 6" },
            { .id = 18, .name = "gate5", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[5]), .flags = kParamClamp, .label = "Gate 6", .choices = kGateNames },
            { .id = 19, .name = "pitch6", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 55.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[6]), .flags = kParamClamp, .label = "Pitch 7" },
            { .id = 20, .name = "pulses6", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[6]), .flags = kParamClamp, .label = "Pulses 7" },
            { .id = 21, .name = "gate6", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[6]), .flags = kParamClamp, .label = "Gate 7", .choices = kGateNames },
            { .id = 22, .name = "pitch7", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 53.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pitch[7]), .flags = kParamClamp, .label = "Pitch 8" },
            { .id = 23, .name = "pulses7", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, pulses[7]), .flags = kParamClamp, .label = "Pulses 8" },
            { .id = 24, .name = "gate7", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(M185SequencerParams, gate[7]), .flags = kParamClamp, .label = "Gate 8", .choices = kGateNames },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Pulse, "Clock" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Notes" } };
      }

      double M185SequencerModuleAdapter::intervalBeats(int interval)
      {
         return kIntervalBeats[std::max(0, std::min(13, interval))];
      }

      ParamTable M185SequencerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> M185SequencerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> M185SequencerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void M185SequencerModuleAdapter::step(M185SequencerState& state,
                                            const M185SequencerParams& params,
                                            float velocity,
                                            double beat,
                                            NoteWriter& writer)
      {
         auto advanceToPlayedStage = [&]
         {
            for (int hop = 0; hop < kM185Stages && state.tick >= params.pulses[state.stage]; ++hop)
            {
               state.tick = 0;
               state.stage = (state.stage + 1) % kM185Stages;
            }
         };
         advanceToPlayedStage();

         const int gate = params.gate[state.stage];
         const bool empty = params.pulses[state.stage] <= 0; // every stage has no pulses
         const bool stop = empty || state.tick == 0 || gate == kRepeat || gate == kOnce;
         const bool play = !empty && (gate == kRepeat || (state.tick == 0 && (gate == kOnce || gate == kHold)));

         writer.atBeat(beat);
         if (stop && state.sounding >= 0)
         {
            writer.push(state.sounding, 0.0f, false);
            state.sounding = -1;
         }
         if (play)
         {
            state.sounding = params.pitch[state.stage];
            writer.push(state.sounding, velocity, true);
         }
         ++state.tick;
         advanceToPlayedStage();
      }

      void M185SequencerModuleAdapter::emitNotesForBeatRange(void* runtimeState,
                                                             const void* paramsPtr,
                                                             double beatStart,
                                                             double beatEnd,
                                                             WasmNoteEvent* outNotes,
                                                             int maxNotes,
                                                             int& outCount,
                                                             const WasmPulseEvent* pulses,
                                                             int pulseCount) const
      {
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !paramsPtr || !writer.valid())
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);

         // Non-null when a cable is at Clock, pulses this block or not: it replaces the transport.
         if (pulses)
         {
            for (int i = 0; i < pulseCount; ++i)
            {
               if (pulseInBeatRange(pulses[i].timeBeats, beatStart, beatEnd))
                  step(state, params, pulses[i].strength, pulses[i].timeBeats, writer);
            }
            return;
         }
         const double interval = intervalBeats(params.interval);
         if (interval <= 0.0)
         {
            // "none" with nothing cabled: no tick will come to end the note.
            if (state.sounding >= 0)
            {
               writer.atBeat(beatStart);
               writer.push(state.sounding, 0.0f, false);
               state.sounding = -1;
            }
            return;
         }
         forEachGridStep(beatStart, beatEnd, interval, 0.0,
                         [&](long long, double beat)
                         {
                            step(state, params, 1.0f, beat, writer);
                         });
      }

      bool M185SequencerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         // The sounding note is kept: the first tick after Play ends it.
         auto& state = stateOf(runtimeState);
         state.stage = 0;
         state.tick = 0;
         return true;
      }

      BESPOKE_REGISTER_MODULE(M185SequencerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
