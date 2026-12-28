/**
 * BespokeSynth WASM - Note strummer adapter implementation
 */

#include "BespokeWasm/adapters/NoteStrummerModuleAdapter.h"
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "strum", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(NoteStrummerParams, strum), .flags = kParamClamp, .label = "Strum" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

         constexpr float kStrumVelocity = 1.0f;
      }

      ParamTable NoteStrummerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteStrummerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteStrummerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteStrummerModuleAdapter::processNotes(void* runtimeState,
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

         const float strum = paramsOf(paramsPtr).strum;
         if (!state.primed)
         {
            state.position = strum;
            state.primed = true;
         }

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
            {
               // A note not strummed yet starts from where its gesture is by then.
               for (int i = 0; in.noteId != 0 && i < state.count; ++i)
               {
                  if (state.keys[i].gesture.noteId == in.noteId)
                     state.keys[i].gesture.expression = in.expression;
               }
               writer.pushExpression(in);
               continue;
            }
            if (in.pitch < 0 || in.pitch > 127)
               continue;
            if (isPitchBendEvent(in))
            {
               for (int i = 0; i < state.count; ++i)
               {
                  NoteStrummerState::Key& key = state.keys[i];
                  if (key.pitch == in.pitch && (in.noteId == 0 || key.gesture.noteId == in.noteId))
                     key.bend = in.pitchBend;
               }
               writer.pushBend(in.pitch, in.pitchBend, in.channel);
               continue;
            }
            if (in.isNoteOn)
            {
               if (state.count < kStrummerMaxNotes)
                  state.keys[state.count++] = { in.pitch, in.channel, gestureOf(in), false, in.pitchBend };
               continue;
            }
            // The release passes at once. It ends its own gesture's copy of the key; one that
            // names no held gesture ends them all.
            bool ownGesture = false;
            for (int i = 0; in.noteId != 0 && i < state.count; ++i)
               ownGesture = ownGesture || (state.keys[i].pitch == in.pitch && state.keys[i].gesture.noteId == in.noteId);
            bool releasedPlain = false; // copies without a gesture share one voice
            int kept = 0;
            for (int i = 0; i < state.count; ++i)
            {
               const NoteStrummerState::Key& key = state.keys[i];
               if (key.pitch != in.pitch || (ownGesture && key.gesture.noteId != in.noteId))
               {
                  state.keys[kept++] = key;
                  continue;
               }
               if (key.sounding && (key.gesture.noteId != 0 || !releasedPlain))
               {
                  writer.pushOff(key.pitch, key.channel, key.gesture.noteId);
                  releasedPlain = releasedPlain || key.gesture.noteId == 0;
               }
            }
            state.count = kept;
         }

         const float change = strum - state.position;
         const float last = state.position;
         state.position = strum;
         if (change == 0.0f || std::fabs(change) > 0.99f)
            return;
         writer.atBeat(-1.0);
         for (int step = 0; step < state.count; ++step)
         {
            // Notes crossed in one block sound in sweep order.
            const int index = change > 0.0f ? step : state.count - 1 - step;
            const float position = (static_cast<float>(index) + 0.5f) / static_cast<float>(state.count);
            const float offset = position - last;
            if (change * offset <= 0.0f || std::fabs(offset) > std::fabs(change))
               continue;
            NoteStrummerState::Key& key = state.keys[index];
            if (key.sounding)
               writer.pushOff(key.pitch, key.channel, key.gesture.noteId);
            writer.push(key.pitch, kStrumVelocity, true, key.channel, 0, key.bend, key.gesture);
            key.sounding = true;
         }
      }

      bool NoteStrummerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         // Held keys stay: their releases must still find what is sounding.
         (void)runtimeState;
         return true;
      }

      BESPOKE_REGISTER_MODULE(NoteStrummerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
