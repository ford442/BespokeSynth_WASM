/**
 * BespokeSynth WASM - Euclidean sequencer adapter implementation
 */

#include "BespokeWasm/adapters/EuclideanSequencerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "steps0", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, steps[0]), .flags = kParamClamp, .label = "Steps 1" },
            { .id = 1, .name = "onsets0", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, onsets[0]), .flags = kParamClamp, .label = "Hits 1" },
            { .id = 2, .name = "rotation0", .minValue = -16.0f, .maxValue = 16.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, rotation[0]), .flags = kParamClamp, .label = "Rotate 1" },
            { .id = 3, .name = "note0", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 48.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, note[0]), .flags = kParamClamp, .label = "Pitch 1" },
            { .id = 4, .name = "offset0", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(EuclideanSequencerParams, offset[0]), .flags = kParamClamp, .label = "Offset 1", .display = ParamDisplay::Decimal },
            { .id = 5, .name = "steps1", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 12.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, steps[1]), .flags = kParamClamp, .label = "Steps 2" },
            { .id = 6, .name = "onsets1", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, onsets[1]), .flags = kParamClamp, .label = "Hits 2" },
            { .id = 7, .name = "rotation1", .minValue = -16.0f, .maxValue = 16.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, rotation[1]), .flags = kParamClamp, .label = "Rotate 2" },
            { .id = 8, .name = "note1", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 55.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, note[1]), .flags = kParamClamp, .label = "Pitch 2" },
            { .id = 9, .name = "offset1", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(EuclideanSequencerParams, offset[1]), .flags = kParamClamp, .label = "Offset 2", .display = ParamDisplay::Decimal },
            { .id = 10, .name = "steps2", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 8.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, steps[2]), .flags = kParamClamp, .label = "Steps 3" },
            { .id = 11, .name = "onsets2", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, onsets[2]), .flags = kParamClamp, .label = "Hits 3" },
            { .id = 12, .name = "rotation2", .minValue = -16.0f, .maxValue = 16.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, rotation[2]), .flags = kParamClamp, .label = "Rotate 3" },
            { .id = 13, .name = "note2", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 60.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, note[2]), .flags = kParamClamp, .label = "Pitch 3" },
            { .id = 14, .name = "offset2", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(EuclideanSequencerParams, offset[2]), .flags = kParamClamp, .label = "Offset 3", .display = ParamDisplay::Decimal },
            { .id = 15, .name = "steps3", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 10.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, steps[3]), .flags = kParamClamp, .label = "Steps 4" },
            { .id = 16, .name = "onsets3", .minValue = 0.0f, .maxValue = 32.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, onsets[3]), .flags = kParamClamp, .label = "Hits 4" },
            { .id = 17, .name = "rotation3", .minValue = -16.0f, .maxValue = 16.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, rotation[3]), .flags = kParamClamp, .label = "Rotate 4" },
            { .id = 18, .name = "note3", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 64.0f, .kind = ParamKind::IntRound, .offset = offsetof(EuclideanSequencerParams, note[3]), .flags = kParamClamp, .label = "Pitch 4" },
            { .id = 19, .name = "offset3", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(EuclideanSequencerParams, offset[3]), .flags = kParamClamp, .label = "Offset 4", .display = ParamDisplay::Decimal },
            { .id = 20, .name = "shortnotes", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(EuclideanSequencerParams, shortNotes), .flags = kParamClamp, .label = "Short notes" },
            { .id = 21, .name = "velocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(EuclideanSequencerParams, velocity), .flags = kParamClamp, .label = "Velocity" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = {
            { PortType::Note, "Notes" },
            { PortType::Note, "Ring 1" },
            { PortType::Note, "Ring 2" },
            { PortType::Note, "Ring 3" },
            { PortType::Note, "Ring 4" },
         };
         constexpr double kShortNoteBeats = 0.25;
      }

      bool EuclideanSequencerModuleAdapter::isHit(int steps, int onsets, int rotation, int step)
      {
         if (steps <= 0 || onsets <= 0)
            return false;
         if (onsets >= steps)
            return true;
         // Bresenham's spread, then rotated so that step 0 is a hit before `rotation` applies.
         const int shifted = wrapStep(step + (steps + onsets - 1) / onsets - 1 + rotation, steps);
         return (shifted + 1) * onsets / steps > shifted * onsets / steps;
      }

      ParamTable EuclideanSequencerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> EuclideanSequencerModuleAdapter::inputPorts() const
      {
         return {};
      }

      std::span<const PortDescriptor> EuclideanSequencerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void EuclideanSequencerModuleAdapter::emitNotesForBeatRange(void* runtimeState,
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

         NoteStarts<64> starts;
         for (int ring = 0; ring < kEuclideanRings; ++ring)
         {
            const int steps = std::min(params.steps[ring], kEuclideanMaxSteps);
            const int onsets = std::min(params.onsets[ring], steps);
            if (steps <= 0 || onsets <= 0)
               continue;
            const double stepBeats = kBeatsPerMeasure / steps;
            const double length = params.shortNotes ? kShortNoteBeats : stepBeats;
            forEachGridStep(beatStart, beatEnd, stepBeats, -params.offset[ring] * kBeatsPerMeasure,
                            [&](long long index, double beat)
                            {
                               if (isHit(steps, onsets, params.rotation[ring], wrapStep(index, steps)))
                                  starts.add(beat, beat + length, params.note[ring], params.velocity, ring + 1);
                            });
         }
         starts.play(writer, state.offs);
         releaseBlock(writer, state.offs, beatEnd);
      }

      bool EuclideanSequencerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         stateOf(runtimeState).offs.rewind();
         return true;
      }

      BESPOKE_REGISTER_MODULE(EuclideanSequencerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
