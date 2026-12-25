/**
 * BespokeSynth WASM - Expression-to-modulation adapter base implementation
 */

#include "BespokeWasm/ExpressionCvAdapter.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { .type = PortType::Modulation, .name = "Mod", .unipolar = true } };

         int findHeld(const ExpressionCvState& state, const WasmNoteEvent& note)
         {
            for (int i = state.heldCount - 1; i >= 0; --i)
            {
               const auto& held = state.held[i];
               if (held.noteId == note.noteId && (isExpressionEvent(note) || held.pitch == note.pitch))
                  return i;
            }
            return -1;
         }

         void removeHeld(ExpressionCvState& state, int index)
         {
            std::copy(state.held + index + 1, state.held + state.heldCount, state.held + index);
            --state.heldCount;
         }
      }

      std::span<const PortDescriptor> ExpressionCvAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> ExpressionCvAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void ExpressionCvAdapter::processAudio(void* runtimeState,
                                             const void* paramsPtr,
                                             float* const* channels,
                                             const WasmAudioProcessContext& context) const
      {
         float* out = channels ? channels[0] : nullptr;
         if (!runtimeState || !paramsPtr || !out || context.numSamples <= 0)
            return;
         auto& state = *static_cast<ExpressionCvState*>(runtimeState);
         const auto& params = *static_cast<const ExpressionCvParams*>(paramsPtr);

         const auto as = [](float value)
         {
            return NoteExpression{ 0.0f, value, 0.0f };
         };
         if (!state.started)
         {
            state.started = true;
            state.smoothed.start({ 0, as(plainNoteValue()) });
         }

         for (int n = 0; n < context.noteCount; ++n)
         {
            const WasmNoteEvent& note = context.notes[n];
            if (isPitchBendEvent(note))
               continue;
            const int index = findHeld(state, note);
            const float before = state.heldCount > 0 ? state.held[state.heldCount - 1].value : -1.0f;
            if (isExpressionEvent(note))
            {
               if (index < 0)
                  continue;
               state.held[index].value = valueOf(note.expression);
            }
            else if (!note.isNoteOn)
            {
               if (index < 0)
                  continue;
               removeHeld(state, index);
               if (state.heldCount == 0)
                  continue; // the value stays where the last note left it
            }
            else
            {
               const bool alone = state.heldCount == 0;
               if (index >= 0)
                  removeHeld(state, index);
               else if (state.heldCount == ExpressionCvState::kMaxHeld)
                  removeHeld(state, 0);
               const float value = note.noteId != 0 ? valueOf(note.expression) : plainNoteValue();
               state.held[state.heldCount++] = { note.noteId, note.pitch, value };
               if (alone)
               {
                  state.smoothed.start({ 0, as(value) });
                  continue;
               }
            }
            const float after = state.held[state.heldCount - 1].value;
            if (after != before)
               state.smoothed.moveTo(as(after), context.sampleRate);
         }

         state.smoothed.advance(context.numSamples);
         const float span = params.max - params.min;
         const float from = params.min + span * state.smoothed.from().pressure;
         const float to = params.min + span * state.smoothed.value().pressure;
         const float step = (to - from) / static_cast<float>(context.numSamples);
         for (int i = 0; i < context.numSamples; ++i)
            out[i] = from + step * static_cast<float>(i + 1);
      }

   } // namespace wasm
} // namespace bespoke
