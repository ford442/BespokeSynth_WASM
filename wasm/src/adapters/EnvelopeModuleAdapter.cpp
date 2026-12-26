/**
 * BespokeSynth WASM - Envelope modulator adapter implementation
 */

#include "BespokeWasm/adapters/EnvelopeModuleAdapter.h"
#include "BespokeWasm/ModulationTriggers.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "attack", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 10.0f, .offset = offsetof(EnvelopeParams, attack), .flags = kParamClamp },
            { .id = 1, .name = "decay", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(EnvelopeParams, decay), .flags = kParamClamp },
            { .id = 2, .name = "sustain", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(EnvelopeParams, sustain), .flags = kParamClamp },
            { .id = 3, .name = "release", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 300.0f, .offset = offsetof(EnvelopeParams, release), .flags = kParamClamp },
            { .id = 4, .name = "low", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(EnvelopeParams, low), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp },
            { .id = 5, .name = "high", .minValue = -1.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .offset = offsetof(EnvelopeParams, high), .smoothingMs = kParamSmoothingMs, .flags = kParamClamp },
            { .id = 6, .name = "useVelocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(EnvelopeParams, useVelocity) },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Trigger" }, { PortType::Pulse, "Pulse" } };
         // 0..1 with the default range: a cable onto a control is unipolar unless set otherwise.
         constexpr PortDescriptor kOutputs[] = { { .type = PortType::Modulation, .name = "Mod", .unipolar = true } };

         void render(EnvelopeAdapterRuntimeState& state, const EnvelopeParams& params, float* out, int from, int to)
         {
            const float span = params.high - params.low;
            for (int i = from; i < to; ++i)
            {
               const float level = state.envelope.next();
               if (state.oneShot && state.envelope.stage() == dsp::Envelope::Stage::Sustain)
               {
                  state.oneShot = false;
                  if (state.held.count() == 0)
                     state.envelope.stop();
               }
               out[i] = params.low + span * level;
            }
         }
      }

      ParamTable EnvelopeModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> EnvelopeModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> EnvelopeModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      float EnvelopeModuleAdapter::tapPhase(const void* runtimeState, const void* paramsPtr, double beat) const
      {
         (void)beat;
         if (!runtimeState || !paramsPtr)
            return -1.0f;
         const auto& state = *static_cast<const EnvelopeAdapterRuntimeState*>(runtimeState);
         const float sustain = std::max(0.0f, std::min(1.0f, static_cast<const EnvelopeParams*>(paramsPtr)->sustain));
         const float level = std::max(0.0f, std::min(1.0f, state.envelope.level()));
         switch (state.envelope.stage())
         {
            case dsp::Envelope::Stage::Attack:
               return 0.25f * level;
            case dsp::Envelope::Stage::Decay:
               return 0.25f + 0.25f * (sustain < 1.0f ? std::min(1.0f, (1.0f - level) / (1.0f - sustain)) : 1.0f);
            case dsp::Envelope::Stage::Sustain:
               return 0.625f;
            case dsp::Envelope::Stage::Release:
               return 0.75f + 0.25f * (sustain > 0.0f ? 1.0f - std::min(1.0f, level / sustain) : 1.0f);
            default:
               return -1.0f;
         }
      }

      void EnvelopeModuleAdapter::processAudio(void* runtimeState,
                                               const void* paramsPtr,
                                               float* const* channels,
                                               const WasmAudioProcessContext& context) const
      {
         float* out = channels ? channels[0] : nullptr;
         if (!runtimeState || !paramsPtr || !out)
            return;
         auto& state = *static_cast<EnvelopeAdapterRuntimeState*>(runtimeState);
         const auto& params = *static_cast<const EnvelopeParams*>(paramsPtr);
         state.envelope.prepare({ params.attack, params.decay, params.sustain, params.release }, context.sampleRate);

         // Notes have no in-block time and apply at frame 0; pulses split the block on their frame.
         if (state.held.sourceChanged(context.noteSourceKey))
            state.envelope.stop();
         for (int n = 0; n < context.noteCount; ++n)
         {
            const WasmNoteEvent& note = context.notes[n];
            const HeldNotes::Change change = state.held.apply(note);
            if (change == HeldNotes::Change::Pressed)
            {
               state.oneShot = false;
               state.envelope.start(params.useVelocity ? std::min(1.0f, note.velocity) : 1.0f);
            }
            else if (change == HeldNotes::Change::LastLifted)
            {
               state.envelope.stop();
            }
         }

         int frame = 0;
         for (int p = 0; p < context.pulseCount; ++p)
         {
            const int at = std::max(frame, beatToBlockFrame(context, context.pulses[p].timeBeats));
            render(state, params, out, frame, at);
            frame = at;
            state.oneShot = true;
            state.envelope.start(params.useVelocity ? std::max(0.0f, std::min(1.0f, context.pulses[p].strength)) : 1.0f);
         }
         render(state, params, out, frame, context.numSamples);
      }

      BESPOKE_REGISTER_MODULE(EnvelopeModuleAdapter);

   } // namespace wasm
} // namespace bespoke
