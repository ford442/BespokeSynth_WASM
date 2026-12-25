/**
 * BespokeSynth WASM - Note filter (Note processor) adapter implementation
 */

#include "BespokeWasm/adapters/NoteFilterModuleAdapter.h"
#include "BespokeWasm/NoteProcessorUtil.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "low", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteFilterParams, low), .flags = kParamClamp },
            { .id = 1, .name = "high", .minValue = 0.0f, .maxValue = 127.0f, .defaultValue = 127.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteFilterParams, high), .flags = kParamClamp },
            { .id = 2, .name = "mode", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Choice1, .offset = offsetof(NoteFilterParams, passOutside), .flags = kParamClamp },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Notes" } };

      }

      bool NoteFilterModuleAdapter::passes(const NoteFilterParams& params, int pitch)
      {
         const bool inside = pitch >= params.low && pitch <= params.high;
         return inside != params.passOutside;
      }

      ParamTable NoteFilterModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteFilterModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteFilterModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteFilterModuleAdapter::processNotes(void* runtimeState,
                                                 const void* paramsPtr,
                                                 const WasmNoteProcessBlock& block,
                                                 WasmNoteEvent* outNotes,
                                                 int maxNotes,
                                                 int& outCount) const
      {
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !paramsPtr || !writer.valid())
            return;

         auto& state = *static_cast<NoteFilterRuntimeState*>(runtimeState);
         const auto& params = *static_cast<const NoteFilterParams*>(paramsPtr);

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
            {
               writer.pushExpression(in); // a blocked note's reaches nothing: no note has its id
               continue;
            }
            if (in.pitch < 0 || in.pitch > 127)
               continue;
            uint64_t& word = state.passed[in.pitch >> 6];
            const uint64_t bit = uint64_t{ 1 } << (in.pitch & 63);
            if (isPitchBendEvent(in))
            {
               if (word & bit)
                  writer.pushBend(in.pitch, in.pitchBend, in.channel);
               continue;
            }
            if (in.isNoteOn)
            {
               if (!passes(params, in.pitch))
                  continue;
               // Another gesture on a sounding key takes it over, so one note-off per key is enough.
               if ((word & bit) && state.noteId[in.pitch] != in.noteId)
                  writer.pushOff(in.pitch, in.channel, state.noteId[in.pitch]);
               word |= bit;
               state.noteId[in.pitch] = in.noteId;
               writer.push(in.pitch, in.velocity, true, in.channel, 0, in.pitchBend, gestureOf(in));
            }
            else if ((word & bit) && state.noteId[in.pitch] == in.noteId)
            {
               word &= ~bit;
               writer.pushOff(in.pitch, in.channel, in.noteId);
            }
         }
      }

      BESPOKE_REGISTER_MODULE(NoteFilterModuleAdapter);

   } // namespace wasm
} // namespace bespoke
