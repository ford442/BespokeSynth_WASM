/**
 * BespokeSynth WASM - Keyboard display adapter implementation
 */

#include "BespokeWasm/adapters/KeyboardDisplayModuleAdapter.h"
#include "BespokeWasm/NoteProcessorUtil.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "root", .minValue = 0.0f, .maxValue = 8.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(KeyboardDisplayParams, rootOctave), .flags = kParamClamp, .label = "Root octave", },
            { .id = 1, .name = "octaves", .minValue = 1.0f, .maxValue = 6.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(KeyboardDisplayParams, octaves), .flags = kParamClamp, .label = "Octaves", },
         };
         static_assert(paramTableIdsAreIndices(kParams));
         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };
      }

      ParamTable KeyboardDisplayModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> KeyboardDisplayModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> KeyboardDisplayModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void KeyboardDisplayModuleAdapter::processNotes(void* runtimeState,
                                                      const void* paramsPtr,
                                                      const WasmNoteProcessBlock& block,
                                                      WasmNoteEvent* outNotes,
                                                      int maxNotes,
                                                      int& outCount) const
      {
         (void)runtimeState;
         (void)paramsPtr;
         NoteWriter writer(outNotes, maxNotes, outCount);

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
               writer.pushExpression(in);
            else
               writer.forward(in);
         }
      }

      BESPOKE_REGISTER_MODULE(KeyboardDisplayModuleAdapter);
   } // namespace wasm
} // namespace bespoke
