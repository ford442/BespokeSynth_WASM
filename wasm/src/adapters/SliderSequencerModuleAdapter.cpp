/**
 * BespokeSynth WASM - Slider sequencer adapter implementation
 */

#include "BespokeWasm/adapters/SliderSequencerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "division", .minValue = 1.0f, .maxValue = 4.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, division), .flags = kParamClamp, .label = "Division" },
            { .id = 1, .name = "time0", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SliderSequencerParams, time[0]), .flags = kParamClamp, .label = "Time 1" },
            { .id = 2, .name = "vel0", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(SliderSequencerParams, velocity[0]), .flags = kParamClamp, .label = "Velocity 1" },
            { .id = 3, .name = "note0", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 48.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[0]), .flags = kParamClamp, .label = "Pitch 1" },
            { .id = 4, .name = "time1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.125f, .offset = offsetof(SliderSequencerParams, time[1]), .flags = kParamClamp, .label = "Time 2" },
            { .id = 5, .name = "vel1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SliderSequencerParams, velocity[1]), .flags = kParamClamp, .label = "Velocity 2" },
            { .id = 6, .name = "note1", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 51.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[1]), .flags = kParamClamp, .label = "Pitch 2" },
            { .id = 7, .name = "time2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.25f, .offset = offsetof(SliderSequencerParams, time[2]), .flags = kParamClamp, .label = "Time 3" },
            { .id = 8, .name = "vel2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(SliderSequencerParams, velocity[2]), .flags = kParamClamp, .label = "Velocity 3" },
            { .id = 9, .name = "note2", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 55.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[2]), .flags = kParamClamp, .label = "Pitch 3" },
            { .id = 10, .name = "time3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.375f, .offset = offsetof(SliderSequencerParams, time[3]), .flags = kParamClamp, .label = "Time 4" },
            { .id = 11, .name = "vel3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SliderSequencerParams, velocity[3]), .flags = kParamClamp, .label = "Velocity 4" },
            { .id = 12, .name = "note3", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 58.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[3]), .flags = kParamClamp, .label = "Pitch 4" },
            { .id = 13, .name = "time4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(SliderSequencerParams, time[4]), .flags = kParamClamp, .label = "Time 5" },
            { .id = 14, .name = "vel4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(SliderSequencerParams, velocity[4]), .flags = kParamClamp, .label = "Velocity 5" },
            { .id = 15, .name = "note4", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 60.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[4]), .flags = kParamClamp, .label = "Pitch 5" },
            { .id = 16, .name = "time5", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.625f, .offset = offsetof(SliderSequencerParams, time[5]), .flags = kParamClamp, .label = "Time 6" },
            { .id = 17, .name = "vel5", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SliderSequencerParams, velocity[5]), .flags = kParamClamp, .label = "Velocity 6" },
            { .id = 18, .name = "note5", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 63.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[5]), .flags = kParamClamp, .label = "Pitch 6" },
            { .id = 19, .name = "time6", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.75f, .offset = offsetof(SliderSequencerParams, time[6]), .flags = kParamClamp, .label = "Time 7" },
            { .id = 20, .name = "vel6", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(SliderSequencerParams, velocity[6]), .flags = kParamClamp, .label = "Velocity 7" },
            { .id = 21, .name = "note6", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 67.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[6]), .flags = kParamClamp, .label = "Pitch 7" },
            { .id = 22, .name = "time7", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.875f, .offset = offsetof(SliderSequencerParams, time[7]), .flags = kParamClamp, .label = "Time 8" },
            { .id = 23, .name = "vel7", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(SliderSequencerParams, velocity[7]), .flags = kParamClamp, .label = "Velocity 8" },
            { .id = 24, .name = "note7", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 70.0f, .kind = ParamKind::IntRound, .offset = offsetof(SliderSequencerParams, note[7]), .flags = kParamClamp, .label = "Pitch 8" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Notes" } };
         constexpr double kNoteBeats = 0.25;
      }

      ParamTable SliderSequencerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> SliderSequencerModuleAdapter::inputPorts() const
      {
         return {};
      }

      std::span<const PortDescriptor> SliderSequencerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void SliderSequencerModuleAdapter::emitNotesForBeatRange(void* runtimeState,
                                                               const void* paramsPtr,
                                                               double beatStart,
                                                               double beatEnd,
                                                               WasmNoteEvent* outNotes,
                                                               int maxNotes,
                                                               int& outCount,
                                                               const WasmPulseEvent* pulses,
                                                               int pulseCount) const
      {
         (void)pulses;
         (void)pulseCount;
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !paramsPtr || !writer.valid())
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);

         const double cycle = kBeatsPerMeasure / std::max(1, params.division);
         NoteStarts<64> starts;
         for (int line = 0; line < kSliderSequencerLines; ++line)
         {
            if (params.velocity[line] <= 0.0f)
               continue;
            // Position 1 is the start of the next cycle, the same instant as 0.
            const double position = params.time[line] >= 1.0f ? 0.0 : params.time[line];
            forEachGridStep(beatStart, beatEnd, cycle, position * cycle,
                            [&](long long, double beat)
                            {
                               starts.add(beat, beat + kNoteBeats, params.note[line], params.velocity[line]);
                            });
         }
         starts.play(writer, state.offs);
         releaseBlock(writer, state.offs, beatEnd);
      }

      bool SliderSequencerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         stateOf(runtimeState).offs.rewind();
         return true;
      }

      BESPOKE_REGISTER_MODULE(SliderSequencerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
