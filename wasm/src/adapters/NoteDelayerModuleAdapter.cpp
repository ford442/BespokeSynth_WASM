/**
 * BespokeSynth WASM - Note delayer adapter implementation
 */

#include "BespokeWasm/adapters/NoteDelayerModuleAdapter.h"
#include <algorithm>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kUnits[] = { "measures", "ms" };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "units", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteDelayerParams, units), .flags = kParamClamp, .label = "Units", .choices = kUnits },
            { .id = 1, .name = "delay", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.25f, .offset = offsetof(NoteDelayerParams, delay), .flags = kParamClamp, .label = "Delay", .display = ParamDisplay::Decimal },
            { .id = 2, .name = "delayms", .minValue = 0.0f, .maxValue = 500.0f, .defaultValue = 100.0f, .offset = offsetof(NoteDelayerParams, delayMs), .flags = kParamClamp, .label = "Delay ms", .display = ParamDisplay::Millis },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

      }

      ParamTable NoteDelayerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteDelayerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteDelayerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteDelayerModuleAdapter::processNotes(void* runtimeState,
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
         const double delay = params.units == 1 ? params.delayMs * block.bpm / 60000.0 : params.delay * kBeatsPerMeasure;

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& event = block.notes[n];
            const bool keyed = !isExpressionEvent(event) && event.pitch >= 0 && event.pitch < 128;
            const bool noteOff = keyed && !isPitchBendEvent(event) && !event.isNoteOn;
            // The last of the queue is for releases: a stream of bends or pressure must not fill it.
            if (!noteOff && state.held.space() < 64)
               continue;
            double due = noteBeat(block, event) + delay;
            if (keyed)
            {
               due = std::max(due, state.lastBeat[event.pitch]);
               state.lastBeat[event.pitch] = due;
            }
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

      bool NoteDelayerModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         auto& state = stateOf(runtimeState);
         state.held.stop();
         for (double& beat : state.lastBeat)
            beat = 0.0;
         return true;
      }

      BESPOKE_REGISTER_MODULE(NoteDelayerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
