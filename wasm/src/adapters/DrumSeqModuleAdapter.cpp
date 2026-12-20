/**
 * BespokeSynth WASM - Four-track drum step sequencer adapter
 */

#include "BespokeWasm/adapters/DrumSeqModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr double kStepsPerBeat = 4.0;
         constexpr int kDefaultMask[kDrumSeqTracks] = { 0x1111, 0x1010, 0x4444, 0x0000 };
         constexpr int kDefaultPitch[kDrumSeqTracks] = { 36, 38, 42, 45 };

         int clampInt(int value, int lo, int hi)
         {
            return std::max(lo, std::min(hi, value));
         }

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "kick", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = static_cast<float>(kDefaultMask[0]), .kind = ParamKind::Mask16, .offset = offsetof(DrumSeqParams, patternMask[0]) },
            { .id = 1, .name = "snare", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = static_cast<float>(kDefaultMask[1]), .kind = ParamKind::Mask16, .offset = offsetof(DrumSeqParams, patternMask[1]) },
            { .id = 2, .name = "hat", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = static_cast<float>(kDefaultMask[2]), .kind = ParamKind::Mask16, .offset = offsetof(DrumSeqParams, patternMask[2]) },
            { .id = 3, .name = "tom", .minValue = 0.0f, .maxValue = 65535.0f, .defaultValue = static_cast<float>(kDefaultMask[3]), .kind = ParamKind::Mask16, .offset = offsetof(DrumSeqParams, patternMask[3]) },
            { .id = 4, .name = "kickpitch", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = static_cast<float>(kDefaultPitch[0]), .kind = ParamKind::IntRound, .offset = offsetof(DrumSeqParams, pitch[0]), .flags = kParamClamp },
            { .id = 5, .name = "snarepitch", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = static_cast<float>(kDefaultPitch[1]), .kind = ParamKind::IntRound, .offset = offsetof(DrumSeqParams, pitch[1]), .flags = kParamClamp },
            { .id = 6, .name = "hatpitch", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = static_cast<float>(kDefaultPitch[2]), .kind = ParamKind::IntRound, .offset = offsetof(DrumSeqParams, pitch[2]), .flags = kParamClamp },
            { .id = 7, .name = "tompitch", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = static_cast<float>(kDefaultPitch[3]), .kind = ParamKind::IntRound, .offset = offsetof(DrumSeqParams, pitch[3]), .flags = kParamClamp },
            { .id = 8, .name = "steps", .minValue = 1.0f, .maxValue = static_cast<float>(kDrumSeqMaxSteps), .defaultValue = static_cast<float>(kDrumSeqMaxSteps), .kind = ParamKind::IntRound, .offset = offsetof(DrumSeqParams, steps), .flags = kParamClamp },
            { .id = 9, .name = "gate", .minValue = 0.05f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(DrumSeqParams, gate), .flags = kParamClamp },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Pulse, "Clock" } };
         constexpr PortDescriptor kOutputs[] = {
            { PortType::Note, "Kick" },
            { PortType::Note, "Snare" },
            { PortType::Note, "Hat" },
            { PortType::Note, "Tom" },
         };
      }

      ParamTable DrumSeqModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> DrumSeqModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> DrumSeqModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void DrumSeqModuleAdapter::emitNotesForBeatRange(void* runtimeState,
                                                       const void* paramsPtr,
                                                       double beatStart,
                                                       double beatEnd,
                                                       WasmNoteEvent* outNotes,
                                                       int maxNotes,
                                                       int& outCount,
                                                       const WasmPulseEvent* pulses,
                                                       int pulseCount) const
      {
         outCount = 0;
         if (!outNotes || maxNotes <= 0 || !runtimeState || !paramsPtr)
            return;

         auto& state = *static_cast<DrumSeqRuntimeState*>(runtimeState);
         const auto& params = *static_cast<const DrumSeqParams*>(paramsPtr);
         const int steps = clampInt(params.steps, 1, kDrumSeqMaxSteps);
         const double gateBeats = static_cast<double>(params.gate) / kStepsPerBeat;

         auto push = [&](int track, int pitch, float velocity, bool on)
         {
            if (outCount >= maxNotes)
               return;
            WasmNoteEvent event;
            event.pitch = pitch;
            event.velocity = velocity;
            event.isNoteOn = on;
            event.outputPort = track;
            outNotes[outCount++] = event;
         };

         auto releaseDue = [&](double limitBeat)
         {
            for (int track = 0; track < kDrumSeqTracks; ++track)
            {
               if (state.noteIsOn[track] && state.noteOffBeat[track] > beatStart &&
                   state.noteOffBeat[track] <= limitBeat)
               {
                  push(track, state.activePitch[track], 0.0f, false);
                  state.noteIsOn[track] = false;
                  state.noteOffBeat[track] = -1.0;
               }
            }
         };

         for (int i = 0; i < pulseCount && pulses; ++i)
         {
            const double pulseBeat = pulses[i].timeBeats;
            if (pulseBeat < beatStart || pulseBeat >= beatEnd)
               continue;
            releaseDue(pulseBeat);

            const int step = static_cast<int>(state.stepCounter++ % steps);
            for (int track = 0; track < kDrumSeqTracks; ++track)
            {
               if ((params.patternMask[track] & (1 << step)) == 0)
                  continue;
               if (state.noteIsOn[track])
                  push(track, state.activePitch[track], 0.0f, false);
               push(track, params.pitch[track], pulses[i].strength, true);
               state.noteIsOn[track] = true;
               state.activePitch[track] = params.pitch[track];
               state.noteOffBeat[track] = pulseBeat + gateBeats;
            }
         }

         releaseDue(beatEnd);
      }

      BESPOKE_REGISTER_MODULE(DrumSeqModuleAdapter);

   } // namespace wasm
} // namespace bespoke
