/**
 * BespokeSynth WASM - Circle sequencer adapter implementation
 */

#include "BespokeWasm/adapters/CircleSequencerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "length0", .minValue = 1.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, length[0]), .flags = kParamClamp, .label = "Length 1", },
            { .id = 1, .name = "note0", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, note[0]), .flags = kParamClamp, .label = "Pitch 1", },
            { .id = 2, .name = "rotation0", .minValue = -31.0f, .maxValue = 31.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, rotation[0]), .flags = kParamClamp, .label = "Rotate 1", },
            { .id = 3, .name = "offset0", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(CircleSequencerParams, offset[0]), .flags = kParamClamp, .label = "Offset 1", .display = ParamDisplay::Decimal, },
            { .id = 4, .name = "length1", .minValue = 1.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, length[1]), .flags = kParamClamp, .label = "Length 2", },
            { .id = 5, .name = "note1", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, note[1]), .flags = kParamClamp, .label = "Pitch 2", },
            { .id = 6, .name = "rotation1", .minValue = -31.0f, .maxValue = 31.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, rotation[1]), .flags = kParamClamp, .label = "Rotate 2", },
            { .id = 7, .name = "offset1", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(CircleSequencerParams, offset[1]), .flags = kParamClamp, .label = "Offset 2", .display = ParamDisplay::Decimal, },
            { .id = 8, .name = "length2", .minValue = 1.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, length[2]), .flags = kParamClamp, .label = "Length 3", },
            { .id = 9, .name = "note2", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, note[2]), .flags = kParamClamp, .label = "Pitch 3", },
            { .id = 10, .name = "rotation2", .minValue = -31.0f, .maxValue = 31.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, rotation[2]), .flags = kParamClamp, .label = "Rotate 3", },
            { .id = 11, .name = "offset2", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(CircleSequencerParams, offset[2]), .flags = kParamClamp, .label = "Offset 3", .display = ParamDisplay::Decimal, },
            { .id = 12, .name = "length3", .minValue = 1.0f, .maxValue = 32.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, length[3]), .flags = kParamClamp, .label = "Length 4", },
            { .id = 13, .name = "note3", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, note[3]), .flags = kParamClamp, .label = "Pitch 4", },
            { .id = 14, .name = "rotation3", .minValue = -31.0f, .maxValue = 31.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(CircleSequencerParams, rotation[3]), .flags = kParamClamp, .label = "Rotate 4", },
            { .id = 15, .name = "offset3", .minValue = -0.25f, .maxValue = 0.25f, .defaultValue = 0.0f, .offset = offsetof(CircleSequencerParams, offset[3]), .flags = kParamClamp, .label = "Offset 4", .display = ParamDisplay::Decimal, },
            { .id = 16, .name = "ring0a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[0][0]), .display = ParamDisplay::Hidden, },
            { .id = 17, .name = "ring0b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[0][1]), .display = ParamDisplay::Hidden, },
            { .id = 18, .name = "ring1a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[1][0]), .display = ParamDisplay::Hidden, },
            { .id = 19, .name = "ring1b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[1][1]), .display = ParamDisplay::Hidden, },
            { .id = 20, .name = "ring2a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[2][0]), .display = ParamDisplay::Hidden, },
            { .id = 21, .name = "ring2b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[2][1]), .display = ParamDisplay::Hidden, },
            { .id = 22, .name = "ring3a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[3][0]), .display = ParamDisplay::Hidden, },
            { .id = 23, .name = "ring3b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(CircleSequencerParams, cells[3][1]), .display = ParamDisplay::Hidden, },
            { .id = 24, .name = "velocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(CircleSequencerParams, velocity), .flags = kParamClamp, .label = "Velocity", },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Notes" } };
      }

      double CircleSequencerModuleAdapter::noteBeats(int length)
      {
         // A 16th, shorter on dense rings so that steps stay separate.
         if (length >= 24)
            return 0.0625;
         return length > 10 ? 0.125 : 0.25;
      }

      ParamTable CircleSequencerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> CircleSequencerModuleAdapter::inputPorts() const
      {
         return {};
      }

      std::span<const PortDescriptor> CircleSequencerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void CircleSequencerModuleAdapter::emitNotesForBeatRange(void* runtimeState,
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
         for (int ring = 0; ring < kCircleRings; ++ring)
         {
            const int length = std::max(1, std::min(kCircleMaxSteps, params.length[ring]));
            const double stepBeats = kBeatsPerMeasure / length;
            forEachGridStep(beatStart, beatEnd, stepBeats, -params.offset[ring] * kBeatsPerMeasure,
                            [&](long long index, double beat)
                            {
                               const int step = wrapStep(index + params.rotation[ring], length);
                               if (params.cells[ring][step / 16] & (1 << (step % 16)))
                                  starts.add(beat, beat + noteBeats(length), params.note[ring], params.velocity);
                            });
         }
         starts.play(writer, state.offs);
         releaseBlock(writer, state.offs, beatEnd);
      }

      void CircleSequencerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         stateOf(runtimeState).offs.rewind();
      }

      BESPOKE_REGISTER_MODULE(CircleSequencerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
