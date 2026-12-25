/**
 * BespokeSynth WASM - Waveform Viewer adapter implementation
 */

#include "BespokeWasm/adapters/WaveformViewerModuleAdapter.h"
#include "BespokeWasm/TuningTable.h"
#include <algorithm>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "freq", .minValue = 1.0f, .maxValue = 10000.0f, .defaultValue = 220.0f, .offset = offsetof(WaveformViewerParams, freq), .flags = kParamClamp, .label = "Trigger freq", .display = ParamDisplay::Hertz, .logarithmic = true, },
            { .id = 1, .name = "length", .minValue = 128.0f, .maxValue = 2048.0f, .defaultValue = 2048.0f, .kind = ParamKind::IntRound, .offset = offsetof(WaveformViewerParams, length), .flags = kParamClamp, .label = "Length", },
            { .id = 2, .name = "drawgain", .minValue = 0.1f, .maxValue = 5.0f, .defaultValue = 2.0f, .offset = offsetof(WaveformViewerParams, drawGain), .flags = kParamClamp, .label = "Draw gain", .display = ParamDisplay::Decimal, },
         };
         static_assert(paramTableIdsAreIndices(kParams));
         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" }, { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      ParamTable WaveformViewerModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> WaveformViewerModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> WaveformViewerModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void WaveformViewerModuleAdapter::processAudio(void* runtimeState,
                                                     const void* paramsPtr,
                                                     float* const* channels,
                                                     const WasmAudioProcessContext& context) const
      {
         (void)channels;
         if (!runtimeState || !paramsPtr)
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         state.sampleRate = context.sampleRate;
         if (params.freq != state.seenFreq)
         {
            state.seenFreq = params.freq;
            state.noteFrequency = 0.0f;
         }
         for (int n = 0; context.notes && context.noteFrequencies && n < context.noteCount; ++n)
         {
            const WasmNoteEvent& note = context.notes[n];
            if (isExpressionEvent(note) || isPitchBendEvent(note) || !note.isNoteOn || note.pitch < 0 || note.pitch > 127)
               continue;
            state.noteFrequency = noteFrequency(context.noteFrequencies, note.pitch);
         }
      }

      void WaveformViewerModuleAdapter::writeTapData(const void* runtimeState, const void* params, uint8_t* data) const
      {
         if (!runtimeState || !params)
            return;
         const auto& state = *static_cast<const WaveformViewerState*>(runtimeState);
         const float frequency = state.noteFrequency > 0.0f ? state.noteFrequency : paramsOf(params).freq;
         // Two cycles of the trigger frequency, in samples.
         const float period = 2.0f * state.sampleRate / std::max(1.0f, frequency);
         std::memcpy(data, &period, sizeof(period));
      }

      BESPOKE_REGISTER_MODULE(WaveformViewerModuleAdapter);
   } // namespace wasm
} // namespace bespoke
