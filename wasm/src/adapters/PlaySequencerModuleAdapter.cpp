/**
 * BespokeSynth WASM - Play sequencer adapter implementation
 */

#include "BespokeWasm/adapters/PlaySequencerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kIntervalNames[] = { "4n", "4nt", "8n", "8nt", "16n", "16nt", "32n", "64n" };
         constexpr int kStepsPerMeasure[] = { 4, 6, 8, 12, 16, 24, 32, 64 };
         constexpr const char* kMeasureNames[] = { "1", "2", "4", "8", "16" };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "interval", .minValue = 0.0f, .maxValue = 7.0f, .defaultValue = 4.0f, .kind = ParamKind::IntRound, .offset = offsetof(PlaySequencerParams, interval), .flags = kParamClamp, .label = "Interval", .choices = kIntervalNames, },
            { .id = 1, .name = "measures", .minValue = 0.0f, .maxValue = 4.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(PlaySequencerParams, measures), .flags = kParamClamp, .label = "Measures", .choices = kMeasureNames, },
            { .id = 2, .name = "write", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(PlaySequencerParams, write), .flags = kParamClamp, .label = "Write", },
            { .id = 3, .name = "noterepeat", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(PlaySequencerParams, noteRepeat), .flags = kParamClamp, .label = "Note repeat", },
            { .id = 4, .name = "sustain", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(PlaySequencerParams, sustain), .flags = kParamClamp, .label = "Sustain", },
            { .id = 5, .name = "velocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(PlaySequencerParams, velocity), .flags = kParamClamp, .label = "Velocity", },
            { .id = 6, .name = "mutes", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, mutes), .display = ParamDisplay::Hidden, },
            { .id = 7, .name = "lane0a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[0][0]), .display = ParamDisplay::Hidden, },
            { .id = 8, .name = "lane0b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[0][1]), .display = ParamDisplay::Hidden, },
            { .id = 9, .name = "lane0c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[0][2]), .display = ParamDisplay::Hidden, },
            { .id = 10, .name = "lane0d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[0][3]), .display = ParamDisplay::Hidden, },
            { .id = 11, .name = "lane1a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[1][0]), .display = ParamDisplay::Hidden, },
            { .id = 12, .name = "lane1b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[1][1]), .display = ParamDisplay::Hidden, },
            { .id = 13, .name = "lane1c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[1][2]), .display = ParamDisplay::Hidden, },
            { .id = 14, .name = "lane1d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[1][3]), .display = ParamDisplay::Hidden, },
            { .id = 15, .name = "lane2a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[2][0]), .display = ParamDisplay::Hidden, },
            { .id = 16, .name = "lane2b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[2][1]), .display = ParamDisplay::Hidden, },
            { .id = 17, .name = "lane2c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[2][2]), .display = ParamDisplay::Hidden, },
            { .id = 18, .name = "lane2d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[2][3]), .display = ParamDisplay::Hidden, },
            { .id = 19, .name = "lane3a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[3][0]), .display = ParamDisplay::Hidden, },
            { .id = 20, .name = "lane3b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[3][1]), .display = ParamDisplay::Hidden, },
            { .id = 21, .name = "lane3c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[3][2]), .display = ParamDisplay::Hidden, },
            { .id = 22, .name = "lane3d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[3][3]), .display = ParamDisplay::Hidden, },
            { .id = 23, .name = "lane4a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[4][0]), .display = ParamDisplay::Hidden, },
            { .id = 24, .name = "lane4b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[4][1]), .display = ParamDisplay::Hidden, },
            { .id = 25, .name = "lane4c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[4][2]), .display = ParamDisplay::Hidden, },
            { .id = 26, .name = "lane4d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[4][3]), .display = ParamDisplay::Hidden, },
            { .id = 27, .name = "lane5a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[5][0]), .display = ParamDisplay::Hidden, },
            { .id = 28, .name = "lane5b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[5][1]), .display = ParamDisplay::Hidden, },
            { .id = 29, .name = "lane5c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[5][2]), .display = ParamDisplay::Hidden, },
            { .id = 30, .name = "lane5d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[5][3]), .display = ParamDisplay::Hidden, },
            { .id = 31, .name = "lane6a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[6][0]), .display = ParamDisplay::Hidden, },
            { .id = 32, .name = "lane6b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[6][1]), .display = ParamDisplay::Hidden, },
            { .id = 33, .name = "lane6c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[6][2]), .display = ParamDisplay::Hidden, },
            { .id = 34, .name = "lane6d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[6][3]), .display = ParamDisplay::Hidden, },
            { .id = 35, .name = "lane7a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[7][0]), .display = ParamDisplay::Hidden, },
            { .id = 36, .name = "lane7b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[7][1]), .display = ParamDisplay::Hidden, },
            { .id = 37, .name = "lane7c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[7][2]), .display = ParamDisplay::Hidden, },
            { .id = 38, .name = "lane7d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[7][3]), .display = ParamDisplay::Hidden, },
            { .id = 39, .name = "lane8a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[8][0]), .display = ParamDisplay::Hidden, },
            { .id = 40, .name = "lane8b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[8][1]), .display = ParamDisplay::Hidden, },
            { .id = 41, .name = "lane8c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[8][2]), .display = ParamDisplay::Hidden, },
            { .id = 42, .name = "lane8d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[8][3]), .display = ParamDisplay::Hidden, },
            { .id = 43, .name = "lane9a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[9][0]), .display = ParamDisplay::Hidden, },
            { .id = 44, .name = "lane9b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[9][1]), .display = ParamDisplay::Hidden, },
            { .id = 45, .name = "lane9c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[9][2]), .display = ParamDisplay::Hidden, },
            { .id = 46, .name = "lane9d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[9][3]), .display = ParamDisplay::Hidden, },
            { .id = 47, .name = "lane10a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[10][0]), .display = ParamDisplay::Hidden, },
            { .id = 48, .name = "lane10b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[10][1]), .display = ParamDisplay::Hidden, },
            { .id = 49, .name = "lane10c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[10][2]), .display = ParamDisplay::Hidden, },
            { .id = 50, .name = "lane10d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[10][3]), .display = ParamDisplay::Hidden, },
            { .id = 51, .name = "lane11a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[11][0]), .display = ParamDisplay::Hidden, },
            { .id = 52, .name = "lane11b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[11][1]), .display = ParamDisplay::Hidden, },
            { .id = 53, .name = "lane11c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[11][2]), .display = ParamDisplay::Hidden, },
            { .id = 54, .name = "lane11d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[11][3]), .display = ParamDisplay::Hidden, },
            { .id = 55, .name = "lane12a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[12][0]), .display = ParamDisplay::Hidden, },
            { .id = 56, .name = "lane12b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[12][1]), .display = ParamDisplay::Hidden, },
            { .id = 57, .name = "lane12c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[12][2]), .display = ParamDisplay::Hidden, },
            { .id = 58, .name = "lane12d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[12][3]), .display = ParamDisplay::Hidden, },
            { .id = 59, .name = "lane13a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[13][0]), .display = ParamDisplay::Hidden, },
            { .id = 60, .name = "lane13b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[13][1]), .display = ParamDisplay::Hidden, },
            { .id = 61, .name = "lane13c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[13][2]), .display = ParamDisplay::Hidden, },
            { .id = 62, .name = "lane13d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[13][3]), .display = ParamDisplay::Hidden, },
            { .id = 63, .name = "lane14a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[14][0]), .display = ParamDisplay::Hidden, },
            { .id = 64, .name = "lane14b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[14][1]), .display = ParamDisplay::Hidden, },
            { .id = 65, .name = "lane14c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[14][2]), .display = ParamDisplay::Hidden, },
            { .id = 66, .name = "lane14d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[14][3]), .display = ParamDisplay::Hidden, },
            { .id = 67, .name = "lane15a", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[15][0]), .display = ParamDisplay::Hidden, },
            { .id = 68, .name = "lane15b", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[15][1]), .display = ParamDisplay::Hidden, },
            { .id = 69, .name = "lane15c", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[15][2]), .display = ParamDisplay::Hidden, },
            { .id = 70, .name = "lane15d", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = 0.0f, .kind = ParamKind::Mask16, .offset = offsetof(PlaySequencerParams, cells[15][3]), .display = ParamDisplay::Hidden, },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };
      }

      ParamTable PlaySequencerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> PlaySequencerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> PlaySequencerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      int PlaySequencerModuleAdapter::stepsPerMeasure(int interval)
      {
         return kStepsPerMeasure[std::max(0, std::min(7, interval))];
      }

      int PlaySequencerModuleAdapter::stepCount(const PlaySequencerParams& params)
      {
         const int measures = 1 << std::max(0, std::min(4, params.measures));
         return std::min(kPlaySequencerMaxSteps, stepsPerMeasure(params.interval) * measures);
      }

      uint64_t PlaySequencerModuleAdapter::laneMask(const PlaySequencerParams& params, int lane)
      {
         uint64_t mask = 0;
         for (int word = 0; word < 4; ++word)
            mask |= static_cast<uint64_t>(params.cells[lane][word] & 0xFFFF) << (16 * word);
         return mask;
      }

      void PlaySequencerModuleAdapter::processNotes(void* runtimeState,
                                                    const void* paramsPtr,
                                                    const WasmNoteProcessBlock& block,
                                                    WasmNoteEvent* outNotes,
                                                    int maxNotes,
                                                    int& outCount) const
      {
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !paramsPtr || !writer.valid())
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);

         // What the controls hold now needs no overlay.
         for (int lane = 0; lane < kPlaySequencerLanes; ++lane)
         {
            const uint64_t cells = laneMask(params, lane);
            state.written[lane] &= ~cells;
            state.erased[lane] &= cells;
         }

         int next = 0;
         const auto takeInput = [&](double until)
         {
            for (; next < block.noteCount && noteBeat(block, block.notes[next]) <= until; ++next)
            {
               const WasmNoteEvent& in = block.notes[next];
               if (isExpressionEvent(in) || isPitchBendEvent(in) || in.pitch < 0 || in.pitch >= kPlaySequencerLanes)
                  continue;
               if (in.isNoteOn)
                  state.pending[in.pitch] = in.velocity;
               else if (params.noteRepeat)
                  state.pending[in.pitch] = 0.0f;
            }
         };

         const int steps = stepCount(params);
         const double stepBeats = kBeatsPerMeasure / stepsPerMeasure(params.interval);
         forEachGridStep(block.beatStart, block.beatEnd, stepBeats, 0.0,
                         [&](long long index, double beat)
                         {
                            takeInput(beat);
                            state.offs.release(writer, beat);
                            const uint64_t bit = uint64_t{ 1 } << wrapStep(index, steps);
                            for (int lane = 0; lane < kPlaySequencerLanes; ++lane)
                            {
                               const bool muted = (params.mutes & (1 << lane)) != 0;
                               if (muted && params.write)
                               {
                                  state.written[lane] &= ~bit;
                                  state.erased[lane] |= laneMask(params, lane) & bit;
                               }
                               const uint64_t cells = (laneMask(params, lane) | state.written[lane]) & ~state.erased[lane];
                               float velocity = !muted && (cells & bit) ? params.velocity : 0.0f;
                               if (state.pending[lane] > 0.0f)
                               {
                                  velocity = state.pending[lane] * params.velocity;
                                  if (params.write)
                                  {
                                     state.written[lane] |= bit & ~laneMask(params, lane);
                                     state.erased[lane] &= ~bit;
                                  }
                                  if (!params.noteRepeat)
                                     state.pending[lane] = 0.0f;
                               }

                               if (state.sustaining[lane] && (velocity <= 0.0f || !params.sustain))
                               {
                                  writer.atBeat(beat);
                                  writer.push(lane, 0.0f, false);
                                  state.sustaining[lane] = false;
                               }
                               if (velocity <= 0.0f)
                                  continue;
                               if (!params.sustain)
                               {
                                  state.offs.play(writer, lane, velocity, beat, beat + stepBeats * 0.5);
                               }
                               else if (!state.sustaining[lane])
                               {
                                  writer.atBeat(beat);
                                  writer.push(lane, velocity, true);
                                  state.sustaining[lane] = true;
                               }
                            }
                         });
         takeInput(block.beatEnd);
         releaseBlock(writer, state.offs, block.beatEnd);
      }

      void PlaySequencerModuleAdapter::writeTapData(const void* runtimeState, const void* paramsPtr, uint8_t* data) const
      {
         (void)paramsPtr;
         if (!runtimeState)
            return;
         const auto& state = *static_cast<const PlaySequencerState*>(runtimeState);
         static_assert(2 * kPlaySequencerLanes * 8 <= kTapDataBytes);
         for (int lane = 0; lane < kPlaySequencerLanes; ++lane)
         {
            for (int byte = 0; byte < 8; ++byte)
            {
               data[lane * 8 + byte] = static_cast<uint8_t>(state.written[lane] >> (8 * byte));
               data[(kPlaySequencerLanes + lane) * 8 + byte] = static_cast<uint8_t>(state.erased[lane] >> (8 * byte));
            }
         }
      }

      void PlaySequencerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         auto& state = stateOf(runtimeState);
         // Sustaining lanes stay, so their releases still go out after Play.
         for (int lane = 0; lane < kPlaySequencerLanes; ++lane)
            state.pending[lane] = 0.0f;
         state.offs.rewind();
      }

      BESPOKE_REGISTER_MODULE(PlaySequencerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
