/**
 * BespokeSynth WASM - Unstable pitch adapter implementation
 */

#include "BespokeWasm/adapters/UnstablePitchModuleAdapter.h"
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "amount", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.2f, .offset = offsetof(UnstablePitchParams, amount), .flags = kParamClamp, .label = "Amount", .display = ParamDisplay::Decimal },
            { .id = 1, .name = "warble", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.1f, .offset = offsetof(UnstablePitchParams, warble), .flags = kParamClamp, .label = "Warble", .display = ParamDisplay::Decimal },
            { .id = 2, .name = "noise", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(UnstablePitchParams, noise), .flags = kParamClamp, .label = "Noise", .display = ParamDisplay::Decimal },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

         constexpr float kBendStep = 0.002f; // semitones: smaller changes are not sent
      }

      ParamTable UnstablePitchModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> UnstablePitchModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> UnstablePitchModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void UnstablePitchModuleAdapter::bindParams(int moduleId, const WasmStringMap& extras, void* params) const
      {
         (void)extras;
         paramsOf(params).moduleId = moduleId;
      }

      float UnstablePitchModuleAdapter::wander(const UnstablePitchParams& params, int voice, double beat, float bpm) const
      {
         const double ms = beat * 60000.0 / bpm;
         const double seed = static_cast<double>((static_cast<long long>(params.moduleId) * 7919) % 10000);
         const double x = ms / 1000.0 * std::fmin(1.0, params.warble * 10.0);
         const double y = voice + ms * params.noise / 5.0;
         const double z = ms * params.warble / 100.0 + seed;
         return static_cast<float>((mNoise.noise(x, y, z) * 2.0 - 1.0) * params.amount);
      }

      void UnstablePitchModuleAdapter::processNotes(void* runtimeState,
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

         // Held notes move first; the ones that start below carry their bend with them.
         writer.atBeat(-1.0);
         for (int pitch = 0; pitch < 128; ++pitch)
         {
            auto& key = state.keys[pitch];
            if (!key.sounding)
               continue;
            const float bend = key.inputBend + wander(params, key.voice, block.beatStart, block.bpm);
            if (std::fabs(bend - key.sentBend) < kBendStep)
               continue;
            writer.pushBend(pitch, bend, key.channel);
            key.sentBend = bend;
         }

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
            {
               writer.pushExpression(in);
               continue;
            }
            if (in.pitch < 0 || in.pitch > 127)
               continue;
            auto& key = state.keys[in.pitch];
            if (isPitchBendEvent(in))
            {
               key.inputBend = in.pitchBend;
               if (key.sounding)
               {
                  key.sentBend = key.inputBend + wander(params, key.voice, block.beatStart, block.bpm);
                  writer.pushBend(in.pitch, key.sentBend, key.channel);
               }
               continue;
            }
            // The late note-off of a gesture another one took this key over from.
            if (!in.isNoteOn && key.sounding && key.noteId != in.noteId)
               continue;
            if (key.sounding)
            {
               writer.pushOff(in.pitch, key.channel, key.noteId);
               key.sounding = false;
            }
            if (!in.isNoteOn)
               continue;
            key.sounding = true;
            key.voice = state.nextVoice;
            state.nextVoice = (state.nextVoice + 1) % kUnstablePitchVoices;
            key.channel = in.channel;
            key.noteId = in.noteId;
            key.inputBend = in.pitchBend;
            key.sentBend = in.pitchBend + wander(params, key.voice, noteBeat(block, in), block.bpm);
            writer.push(in.pitch, in.velocity, true, in.channel, 0, key.sentBend, gestureOf(in));
         }
      }

      bool UnstablePitchModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         // Held keys stay: a release is only passed on for a note this module knows is sounding.
         (void)runtimeState;
         return true;
      }

      BESPOKE_REGISTER_MODULE(UnstablePitchModuleAdapter);
   } // namespace wasm
} // namespace bespoke
