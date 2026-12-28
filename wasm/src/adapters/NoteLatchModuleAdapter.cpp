/**
 * BespokeSynth WASM - Note latch adapter implementation
 */

#include "BespokeWasm/adapters/NoteLatchModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

      }

      ParamTable NoteLatchModuleAdapter::paramTable() const
      {
         return {};
      }

      std::span<const PortDescriptor> NoteLatchModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteLatchModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteLatchModuleAdapter::processNotes(void* runtimeState,
                                                const void* paramsPtr,
                                                const WasmNoteProcessBlock& block,
                                                WasmNoteEvent* outNotes,
                                                int maxNotes,
                                                int& outCount) const
      {
         (void)paramsPtr;
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !writer.valid())
            return;
         auto& state = stateOf(runtimeState);

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
            {
               writer.pushExpression(in);
               continue;
            }
            const int key = in.pitch;
            if (key < 0 || key > 127)
               continue;
            if (isPitchBendEvent(in))
            {
               if (state.latched[key])
                  writer.pushBend(key, in.pitchBend, state.channel[key]);
               continue;
            }
            if (!in.isNoteOn)
               continue;
            if (state.latched[key])
            {
               writer.pushOff(key, state.channel[key], state.noteId[key]);
               state.latched[key] = false;
               continue;
            }
            writer.push(key, in.velocity, true, in.channel, 0, in.pitchBend, gestureOf(in));
            state.latched[key] = true;
            state.channel[key] = in.channel;
            state.noteId[key] = in.noteId;
         }
      }

      bool NoteLatchModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         // Latched notes stay latched: pressing one again must still release its voice.
         (void)runtimeState;
         return true;
      }

      BESPOKE_REGISTER_MODULE(NoteLatchModuleAdapter);
   } // namespace wasm
} // namespace bespoke
