/**
 * BespokeSynth WASM - Note humanizer adapter implementation
 */

#include "BespokeWasm/adapters/NoteHumanizerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "time", .minValue = 0.0f, .maxValue = 500.0f, .defaultValue = 33.0f, .offset = offsetof(NoteHumanizerParams, time), .flags = kParamClamp, .label = "Time", .display = ParamDisplay::Millis },
            { .id = 1, .name = "velocity", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.1f, .offset = offsetof(NoteHumanizerParams, velocity), .flags = kParamClamp, .label = "Velocity" },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

         constexpr float kMinVelocity = 1.0f / 127.0f;
      }

      ParamTable NoteHumanizerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteHumanizerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteHumanizerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteHumanizerModuleAdapter::processNotes(void* runtimeState,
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
         const double beatsPerMs = block.bpm / 60000.0;

         for (int n = 0; n < block.noteCount; ++n)
         {
            WasmNoteEvent event = block.notes[n];
            const double arrival = noteBeat(block, event);
            if (isExpressionEvent(event))
            {
               double delay = 0.0;
               for (int key = 0; key < 128; ++key)
               {
                  if (state.noteId[key] == event.noteId && event.noteId != 0)
                     delay = state.delay[key];
               }
               // The last of the queue is for releases, not for a stream of pressure.
               if (state.held.space() >= 32)
                  state.held.hold(event, arrival + delay);
               continue;
            }
            const int key = event.pitch;
            if (key < 0 || key > 127)
               continue;
            const bool noteOn = !isPitchBendEvent(event) && event.isNoteOn;
            if (noteOn)
            {
               state.delay[key] = state.random.between(0.0f, params.time) * beatsPerMs;
               state.noteId[key] = event.noteId;
               const float spread = state.random.between(1.0f - params.velocity, 1.0f + params.velocity);
               event.velocity = std::max(kMinVelocity, std::min(1.0f, event.velocity * spread));
            }
            const bool noteOff = !isPitchBendEvent(event) && !event.isNoteOn;
            if (!noteOff && state.held.space() < 32)
               continue;
            const double due = std::max(arrival + state.delay[key], state.lastBeat[key]);
            state.lastBeat[key] = due;
            if (!state.held.hold(event, due))
            {
               // A release that cannot wait goes now, and takes its queued note with it.
               state.held.cancelNoteOns(event.pitch, event.noteId);
               writer.at(event);
               writer.forward(event);
            }
         }
         state.held.release(writer, block.beatEnd);
      }

      bool NoteHumanizerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         auto& state = stateOf(runtimeState);
         state.held.stop();
         for (double& beat : state.lastBeat)
            beat = 0.0;
         return true;
      }

      BESPOKE_REGISTER_MODULE(NoteHumanizerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
