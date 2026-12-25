/**
 * BespokeSynth WASM - Polyrhythms adapter implementation
 */

#include "BespokeWasm/adapters/PolyrhythmsModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "length0", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[0]), .flags = kParamClamp, .label = "Length 1", },
            { .id = 1, .name = "note0", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[0]), .flags = kParamClamp, .label = "Pitch 1", },
            { .id = 2, .name = "length1", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[1]), .flags = kParamClamp, .label = "Length 2", },
            { .id = 3, .name = "note1", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[1]), .flags = kParamClamp, .label = "Pitch 2", },
            { .id = 4, .name = "length2", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[2]), .flags = kParamClamp, .label = "Length 3", },
            { .id = 5, .name = "note2", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[2]), .flags = kParamClamp, .label = "Pitch 3", },
            { .id = 6, .name = "length3", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[3]), .flags = kParamClamp, .label = "Length 4", },
            { .id = 7, .name = "note3", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[3]), .flags = kParamClamp, .label = "Pitch 4", },
            { .id = 8, .name = "length4", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[4]), .flags = kParamClamp, .label = "Length 5", },
            { .id = 9, .name = "note4", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[4]), .flags = kParamClamp, .label = "Pitch 5", },
            { .id = 10, .name = "length5", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[5]), .flags = kParamClamp, .label = "Length 6", },
            { .id = 11, .name = "note5", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 5.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[5]), .flags = kParamClamp, .label = "Pitch 6", },
            { .id = 12, .name = "length6", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[6]), .flags = kParamClamp, .label = "Length 7", },
            { .id = 13, .name = "note6", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 6.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[6]), .flags = kParamClamp, .label = "Pitch 7", },
            { .id = 14, .name = "length7", .minValue = 1.0f, .maxValue = 36.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, length[7]), .flags = kParamClamp, .label = "Length 8", },
            { .id = 15, .name = "note7", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 7.0f, .kind = ParamKind::IntRound, .offset = offsetof(PolyrhythmsParams, note[7]), .flags = kParamClamp, .label = "Pitch 8", },
            { .id = 16, .name = "row0a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[0][0]), .display = ParamDisplay::Hidden, },
            { .id = 17, .name = "row0b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[0][1]), .display = ParamDisplay::Hidden, },
            { .id = 18, .name = "row0c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[0][2]), .display = ParamDisplay::Hidden, },
            { .id = 19, .name = "row1a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[1][0]), .display = ParamDisplay::Hidden, },
            { .id = 20, .name = "row1b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[1][1]), .display = ParamDisplay::Hidden, },
            { .id = 21, .name = "row1c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[1][2]), .display = ParamDisplay::Hidden, },
            { .id = 22, .name = "row2a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[2][0]), .display = ParamDisplay::Hidden, },
            { .id = 23, .name = "row2b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[2][1]), .display = ParamDisplay::Hidden, },
            { .id = 24, .name = "row2c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[2][2]), .display = ParamDisplay::Hidden, },
            { .id = 25, .name = "row3a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[3][0]), .display = ParamDisplay::Hidden, },
            { .id = 26, .name = "row3b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[3][1]), .display = ParamDisplay::Hidden, },
            { .id = 27, .name = "row3c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[3][2]), .display = ParamDisplay::Hidden, },
            { .id = 28, .name = "row4a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[4][0]), .display = ParamDisplay::Hidden, },
            { .id = 29, .name = "row4b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[4][1]), .display = ParamDisplay::Hidden, },
            { .id = 30, .name = "row4c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[4][2]), .display = ParamDisplay::Hidden, },
            { .id = 31, .name = "row5a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[5][0]), .display = ParamDisplay::Hidden, },
            { .id = 32, .name = "row5b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[5][1]), .display = ParamDisplay::Hidden, },
            { .id = 33, .name = "row5c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[5][2]), .display = ParamDisplay::Hidden, },
            { .id = 34, .name = "row6a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[6][0]), .display = ParamDisplay::Hidden, },
            { .id = 35, .name = "row6b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[6][1]), .display = ParamDisplay::Hidden, },
            { .id = 36, .name = "row6c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[6][2]), .display = ParamDisplay::Hidden, },
            { .id = 37, .name = "row7a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[7][0]), .display = ParamDisplay::Hidden, },
            { .id = 38, .name = "row7b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[7][1]), .display = ParamDisplay::Hidden, },
            { .id = 39, .name = "row7c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PolyrhythmsParams, cells[7][2]), .display = ParamDisplay::Hidden, },
            { .id = 40, .name = "velocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(PolyrhythmsParams, velocity), .flags = kParamClamp, .label = "Velocity", },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Notes" } };
      }

      ParamTable PolyrhythmsModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> PolyrhythmsModuleAdapter::inputPorts() const
      {
         return {};
      }

      std::span<const PortDescriptor> PolyrhythmsModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void PolyrhythmsModuleAdapter::emitNotesForBeatRange(void* runtimeState,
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
         for (int row = 0; row < kPolyrhythmRows; ++row)
         {
            const int length = std::max(1, std::min(kPolyrhythmMaxSteps, params.length[row]));
            const double stepBeats = kBeatsPerMeasure / length;
            forEachGridStep(beatStart, beatEnd, stepBeats, 0.0,
                            [&](long long index, double beat)
                            {
                               const int step = wrapStep(index, length);
                               if (params.cells[row][step / 16] & (1 << (step % 16)))
                                  starts.add(beat, beat + stepBeats, params.note[row], params.velocity);
                            });
         }
         starts.play(writer, state.offs);
         releaseBlock(writer, state.offs, beatEnd);
      }

      void PolyrhythmsModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         stateOf(runtimeState).offs.rewind();
      }

      BESPOKE_REGISTER_MODULE(PolyrhythmsModuleAdapter);
   } // namespace wasm
} // namespace bespoke
