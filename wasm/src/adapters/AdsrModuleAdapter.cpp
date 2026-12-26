/**
 * BespokeSynth WASM - ADSR envelope adapter implementation
 */

#include "BespokeWasm/adapters/AdsrModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         float clampFloat(float value, float minValue, float maxValue)
         {
            return std::max(minValue, std::min(maxValue, value));
         }

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "attack", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 10.0f, .offset = offsetof(AdsrParams, attack) },
            { .id = 1, .name = "decay", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 120.0f, .offset = offsetof(AdsrParams, decay) },
            { .id = 2, .name = "sustain", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.7f, .offset = offsetof(AdsrParams, sustain) },
            { .id = 3, .name = "release", .minValue = 1.0f, .maxValue = 4000.0f, .defaultValue = 200.0f, .offset = offsetof(AdsrParams, release) },
            { .id = 4, .name = "legato", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(AdsrParams, legato) },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" }, { PortType::Note, "Gate" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      ParamTable AdsrModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> AdsrModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      float AdsrModuleAdapter::tapPhase(const void* runtimeState, const void* paramsPtr, double beat) const
      {
         (void)beat;
         if (!runtimeState || !paramsPtr)
            return -1.0f;
         const auto& state = *static_cast<const AdsrAdapterRuntimeState*>(runtimeState);
         const float sustain = std::max(0.0f, std::min(1.0f, static_cast<const AdsrParams*>(paramsPtr)->sustain));
         const float level = std::max(0.0f, std::min(1.0f, state.level));
         switch (state.stage)
         {
            case AdsrAdapterRuntimeState::Stage::Attack:
               return 0.25f * level;
            case AdsrAdapterRuntimeState::Stage::Decay:
               return 0.25f + 0.25f * (sustain < 1.0f ? std::min(1.0f, (1.0f - level) / (1.0f - sustain)) : 1.0f);
            case AdsrAdapterRuntimeState::Stage::Sustain:
               return 0.625f;
            case AdsrAdapterRuntimeState::Stage::Release:
               return 0.75f + 0.25f * (sustain > 0.0f ? 1.0f - std::min(1.0f, level / sustain) : 1.0f);
            default:
               return -1.0f;
         }
      }

      std::span<const PortDescriptor> AdsrModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      float AdsrModuleAdapter::effectiveReleaseMs(const AdsrParams& params)
      {
         return clampFloat(params.release, 1.0f, 5000.0f);
      }

      void AdsrModuleAdapter::processAudio(void* runtimeState,
                                           const void* paramsPtr,
                                           float* const* channels,
                                           const WasmAudioProcessContext& context) const
      {
         if (!runtimeState || !paramsPtr || !channels)
            return;

         auto& state = *static_cast<AdsrAdapterRuntimeState*>(runtimeState);
         const auto& params = *static_cast<const AdsrParams*>(paramsPtr);
         const float attackSec = clampFloat(params.attack, 1.0f, 5000.0f) * 0.001f;
         const float decaySec = clampFloat(params.decay, 1.0f, 5000.0f) * 0.001f;
         const float sustain = clampFloat(params.sustain, 0.0f, 1.0f);
         const float releaseSec = effectiveReleaseMs(params) * 0.001f;
         const float sampleDt = 1.0f / std::max(1.0f, context.sampleRate);

         auto release = [&state]
         {
            state.stage = AdsrAdapterRuntimeState::Stage::Release;
            state.stageTimeSeconds = 0.0f;
            state.releaseStartLevel = state.level;
         };
         if (state.held.sourceChanged(context.noteSourceKey))
            release();
         for (int n = 0; n < context.noteCount; ++n)
         {
            const WasmNoteEvent& note = context.notes[n];
            if (!isNoteEvent(note))
               continue;
            state.hasReceivedNote = true;
            const bool wereDown = state.held.count() > 0;
            switch (state.held.apply(note))
            {
               case HeldNotes::Change::Pressed:
                  if (params.legato && wereDown)
                     break;
                  state.stage = AdsrAdapterRuntimeState::Stage::Attack;
                  state.stageTimeSeconds = 0.0f;
                  state.attackStartLevel = state.level;
                  break;
               case HeldNotes::Change::LastLifted:
                  release();
                  break;
               case HeldNotes::Change::Lifted:
               case HeldNotes::Change::None:
                  break;
            }
         }

         for (int i = 0; i < context.numSamples; ++i)
         {
            if (!state.hasReceivedNote)
            {
               // Transparent until the first note so free-running patches stay audible.
               continue;
            }

            state.stageTimeSeconds += sampleDt;
            switch (state.stage)
            {
               case AdsrAdapterRuntimeState::Stage::Attack:
               {
                  const float t = attackSec <= 0.0f ? 1.0f : state.stageTimeSeconds / attackSec;
                  state.level = state.attackStartLevel + (1.0f - state.attackStartLevel) * clampFloat(t, 0.0f, 1.0f);
                  if (t >= 1.0f)
                  {
                     state.stage = AdsrAdapterRuntimeState::Stage::Decay;
                     state.stageTimeSeconds = 0.0f;
                     state.level = 1.0f;
                  }
                  break;
               }
               case AdsrAdapterRuntimeState::Stage::Decay:
               {
                  const float t = decaySec <= 0.0f ? 1.0f : state.stageTimeSeconds / decaySec;
                  state.level = 1.0f + (sustain - 1.0f) * clampFloat(t, 0.0f, 1.0f);
                  if (t >= 1.0f)
                  {
                     state.stage = AdsrAdapterRuntimeState::Stage::Sustain;
                     state.level = sustain;
                  }
                  break;
               }
               case AdsrAdapterRuntimeState::Stage::Sustain:
                  state.level = sustain;
                  break;
               case AdsrAdapterRuntimeState::Stage::Release:
               {
                  const float start = state.releaseStartLevel;
                  const float t = releaseSec <= 0.0f ? 1.0f : state.stageTimeSeconds / releaseSec;
                  state.level = start * (1.0f - clampFloat(t, 0.0f, 1.0f));
                  if (t >= 1.0f)
                  {
                     state.stage = AdsrAdapterRuntimeState::Stage::Idle;
                     state.level = 0.0f;
                  }
                  break;
               }
               case AdsrAdapterRuntimeState::Stage::Idle:
               default:
                  state.level = 0.0f;
                  break;
            }

            for (int ch = 0; ch < context.numChannels; ++ch)
               channels[ch][i] *= state.level;
         }
      }

      BESPOKE_REGISTER_MODULE(AdsrModuleAdapter);

   } // namespace wasm
} // namespace bespoke
