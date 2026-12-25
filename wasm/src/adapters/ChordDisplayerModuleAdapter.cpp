/**
 * BespokeSynth WASM - Chord displayer adapter implementation
 */

#include "BespokeWasm/adapters/ChordDisplayerModuleAdapter.h"
#include "BespokeWasm/NoteProcessorUtil.h"
#include "BespokeWasm/ScaleQuantize.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         struct ChordShape
         {
            const char* name;
            int size;
            int intervals[7];
         };

         // Source/ChordDatabase.cpp, in its order.
         constexpr ChordShape kShapes[] = {
            { "", 3, { 0, 4, 7 } },
            { "sus4", 3, { 0, 5, 7 } },
            { "sus2", 3, { 0, 2, 7 } },
            { "2", 4, { 0, 2, 4, 7 } },
            { "4", 4, { 0, 4, 5, 7 } },
            { "6", 4, { 0, 4, 7, 9 } },
            { "7", 4, { 0, 4, 7, 10 } },
            { "9", 5, { 0, 4, 7, 10, 14 } },
            { "11", 6, { 0, 4, 7, 10, 14, 17 } },
            { "13", 7, { 0, 4, 7, 10, 14, 17, 21 } },
            { "6/9", 5, { 0, 4, 7, 9, 14 } },
            { "maj7", 4, { 0, 4, 7, 11 } },
            { "maj9", 5, { 0, 4, 7, 11, 14 } },
            { "maj11", 6, { 0, 4, 7, 11, 14, 17 } },
            { "maj13", 7, { 0, 4, 7, 11, 14, 17, 21 } },
            { "m", 3, { 0, 3, 7 } },
            { "m6", 4, { 0, 3, 7, 9 } },
            { "m7", 4, { 0, 3, 7, 10 } },
            { "m9", 5, { 0, 3, 7, 10, 14 } },
            { "m11", 6, { 0, 3, 7, 10, 14, 17 } },
            { "m13", 7, { 0, 3, 7, 10, 14, 17, 21 } },
            { "aug", 3, { 0, 4, 8 } },
            { "aug7", 4, { 0, 4, 8, 10 } },
            { "aug/maj7", 4, { 0, 4, 8, 11 } },
            { "dim", 3, { 0, 3, 6 } },
            { "dim7", 4, { 0, 3, 6, 9 } },
            { "min7dim5", 4, { 0, 3, 6, 10 } },
            { "dom7dim5", 4, { 0, 4, 6, 10 } },
            { "min/maj7", 4, { 0, 3, 7, 11 } },
         };
         constexpr const char* kNoteNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
         constexpr const char* kNumerals[] = { "I", "II", "III", "IV", "V", "VI", "VII" };

         /** The scale degree of `pitch`: the last degree at or below it, counted from the root. */
         int toneOf(int pitch, int root, int mode)
         {
            const int* degrees = nullptr;
            const int count = scaleModeDegrees(mode, degrees);
            const int relative = ((pitch - root) % 12 + 12) % 12;
            int tone = 0;
            for (int i = 0; i < count; ++i)
            {
               if (degrees[i] <= relative)
                  tone = i;
            }
            return tone;
         }

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };
      }

      std::string ChordDisplayerModuleAdapter::chordName(const int* pitches, int count, int root, int mode)
      {
         if (!pitches || count < 3)
            return "None";
         std::string names;
         for (int inversion = 0; inversion < count; ++inversion)
         {
            for (const ChordShape& shape : kShapes)
            {
               if (shape.size != count)
                  continue;
               const int base = pitches[(count - inversion) % count] - (inversion > 0 ? 12 : 0);
               bool match = true;
               for (int i = 0; match && i < count; ++i)
                  match = shape.intervals[(i + inversion) % count] == pitches[i] - base - (i >= count - inversion ? 12 : 0);
               if (!match)
                  continue;
               if (!names.empty())
                  names += "; ";
               names += kNoteNames[((base % 12) + 12) % 12];
               names += shape.name;
               if (inversion != 0)
                  names += " (" + std::to_string(inversion) + "inv)";
               names += std::string(" (") + kNumerals[toneOf(base, root, mode) % 7] + ")";
            }
         }
         return names.empty() ? "Unknown" : names;
      }

      std::span<const PortDescriptor> ChordDisplayerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> ChordDisplayerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void ChordDisplayerModuleAdapter::processNotes(void* runtimeState,
                                                     const void* paramsPtr,
                                                     const WasmNoteProcessBlock& block,
                                                     WasmNoteEvent* outNotes,
                                                     int maxNotes,
                                                     int& outCount) const
      {
         (void)paramsPtr;
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState)
            return;
         auto& state = stateOf(runtimeState);
         if (block.scale)
         {
            state.root = block.scale->root;
            state.mode = block.scale->mode;
         }

         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            writer.at(in);
            if (isExpressionEvent(in))
               writer.pushExpression(in);
            else
               writer.forward(in);
            if (!isExpressionEvent(in) && !isPitchBendEvent(in) && in.pitch >= 0 && in.pitch < 128)
               state.held[in.pitch] = in.isNoteOn && in.velocity > 0.0f ? 1 : 0;
         }
      }

      void ChordDisplayerModuleAdapter::writeTapData(const void* runtimeState, const void* params, uint8_t* data) const
      {
         (void)params;
         if (!runtimeState)
            return;
         const auto& state = *static_cast<const ChordDisplayerState*>(runtimeState);
         int count = 0;
         for (int pitch = 0; pitch < 128 && count < kChordMaxNotes; ++pitch)
         {
            if (state.held[pitch])
               data[3 + count++] = static_cast<uint8_t>(pitch);
         }
         data[0] = static_cast<uint8_t>(count);
         data[1] = static_cast<uint8_t>(((state.root % 12) + 12) % 12);
         data[2] = static_cast<uint8_t>(state.mode);
      }

      BESPOKE_REGISTER_MODULE(ChordDisplayerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
