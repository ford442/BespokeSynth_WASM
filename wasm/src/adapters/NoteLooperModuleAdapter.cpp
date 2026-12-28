/**
 * BespokeSynth WASM - Note looper adapter implementation
 */

#include "BespokeWasm/adapters/NoteLooperModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "bars", .minValue = 1.0f, .maxValue = 8.0f, .defaultValue = 1.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteLooperParams, bars), .flags = kParamClamp, .label = "Bars" },
            { .id = 1, .name = "write", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(NoteLooperParams, write), .flags = kParamClamp | kParamCommand, .label = "Write" },
            { .id = 2, .name = "mute", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Bool, .offset = offsetof(NoteLooperParams, mute), .flags = kParamClamp, .label = "Del / mute" },
            { .id = 3, .name = "clear", .minValue = 0.0f, .maxValue = 1000000.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteLooperParams, clear), .flags = kParamClamp | kParamCommand, .label = "Clear", .display = ParamDisplay::Hidden },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };
         constexpr double kMinNoteBeats = 1.0 / 64.0;

         double loopBeats(const NoteLooperParams& params)
         {
            return std::max(1, params.bars) * kBeatsPerMeasure;
         }

         double intoLoop(double beat, double length)
         {
            const double wrapped = std::fmod(beat, length);
            return wrapped < 0.0 ? wrapped + length : wrapped;
         }

         double noteLength(const NoteLooperState::Event& event, double length)
         {
            const double span = intoLoop(event.end - event.start, length);
            return std::max(kMinNoteBeats, std::min(length - kMinNoteBeats, span));
         }

         void removeEvent(NoteLooperState& state, int index)
         {
            state.events[index] = state.events[--state.count];
         }

         /** Ends the recording of `pitch` at `beat`. */
         void closeEvent(NoteLooperState& state, int pitch, double beat, double length)
         {
            for (int i = 0; i < state.count; ++i)
            {
               NoteLooperState::Event& event = state.events[i];
               if (!event.open || event.pitch != pitch)
                  continue;
               event.open = false;
               // Held a whole loop or longer: the note fills it.
               event.end = beat - event.born >= length ? event.start + length - kMinNoteBeats : intoLoop(beat, length);
               return;
            }
         }
      }

      ParamTable NoteLooperModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteLooperModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteLooperModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteLooperModuleAdapter::processNotes(void* runtimeState,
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
         const double length = loopBeats(params);
         const bool muted = params.mute && !params.write;
         state.playhead = intoLoop(block.beatEnd, length);

         if (params.clear != state.clearSeen)
         {
            state.clearSeen = params.clear;
            state.count = 0;
            state.offs.releaseAll(writer, block.beatStart);
         }
         if (muted)
            state.offs.releaseAll(writer, block.beatStart);
         if (params.mute && params.write)
         {
            const double at = intoLoop(block.beatStart, length);
            for (int i = state.count - 1; i >= 0; --i)
            {
               const NoteLooperState::Event& event = state.events[i];
               if (!event.open && intoLoop(at - event.start, length) < noteLength(event, length))
                  removeEvent(state, i);
            }
         }

         // The loop's notes that start in this block, in time order.
         NoteStarts<64> starts;
         for (int i = 0; !muted && i < state.count; ++i)
         {
            const NoteLooperState::Event& event = state.events[i];
            if (event.open)
               continue;
            forEachGridStep(block.beatStart, block.beatEnd, length, event.start,
                            [&](long long, double beat)
                            {
                               // Not on the pass that recorded it.
                               if (beat > event.born + 1.0e-6)
                                  starts.add(beat, beat + noteLength(event, length), event.pitch, event.velocity);
                            });
         }

         const auto heldByInput = [&](int pitch)
         {
            return state.held[pitch];
         };
         for (int n = 0; n < block.noteCount; ++n)
         {
            const WasmNoteEvent& in = block.notes[n];
            const double beat = noteBeat(block, in);
            starts.playThrough(writer, state.offs, beat, heldByInput);
            state.offs.release(writer, beat);
            writer.at(in);
            const bool keyed = !isExpressionEvent(in) && !isPitchBendEvent(in) && in.pitch >= 0 && in.pitch < 128;
            if (!keyed)
            {
               writer.forward(in);
               continue;
            }
            if (in.isNoteOn)
            {
               // The key takes the pitch over from the loop.
               state.offs.end(writer, in.pitch, beat);
               writer.at(in);
            }
            writer.forward(in);
            state.held[in.pitch] = in.isNoteOn;
            // A release closes a recording even if `write` went off while the key was down.
            closeEvent(state, in.pitch, beat, length);
            if (in.isNoteOn && params.write && state.count < kNoteLooperMaxEvents)
               state.events[state.count++] = { in.pitch, in.velocity, intoLoop(beat, length), 0.0, beat, true };
         }
         starts.playThrough(writer, state.offs, 1.0e300, heldByInput);
         releaseBlock(writer, state.offs, block.beatEnd);
      }

      void NoteLooperModuleAdapter::writeTapData(const void* runtimeState, const void* paramsPtr, uint8_t* data) const
      {
         if (!runtimeState || !paramsPtr)
            return;
         const auto& state = *static_cast<const NoteLooperState*>(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const double length = loopBeats(params);
         const auto fraction = [length](double beats)
         {
            return static_cast<uint8_t>(std::max(0.0, std::min(255.0, beats / length * 255.0)));
         };

         const int shown = std::min(state.count, kNoteLooperShownEvents);
         data[0] = static_cast<uint8_t>(shown);
         data[1] = fraction(state.playhead);
         data[2] = static_cast<uint8_t>(params.bars);
         data[3] = 0;
         for (int i = 0; i < shown; ++i)
         {
            const NoteLooperState::Event& event = state.events[i];
            uint8_t* out = data + 4 + 4 * i;
            out[0] = static_cast<uint8_t>(event.pitch);
            out[1] = static_cast<uint8_t>(std::max(1.0f, std::min(127.0f, event.velocity * 127.0f)));
            out[2] = fraction(event.start);
            out[3] = fraction(event.open ? intoLoop(state.playhead - event.start, length) : noteLength(event, length));
         }
      }

      bool NoteLooperModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         auto& state = stateOf(runtimeState);
         for (int i = state.count - 1; i >= 0; --i)
         {
            if (state.events[i].open)
               removeEvent(state, i);
            else
               state.events[i].born = -1.0; // the transport restarts at beat 0
         }
         for (bool& held : state.held)
            held = false;
         state.offs.rewind();
         state.playhead = 0.0;
         return true;
      }

      BESPOKE_REGISTER_MODULE(NoteLooperModuleAdapter);
   } // namespace wasm
} // namespace bespoke
