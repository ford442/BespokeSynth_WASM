/**
 * BespokeSynth WASM - Expression-to-modulation adapter base (pressuretocv, slidetocv)
 *
 * One dimension of the performed expression as a modulation output, mapped from 0..1 to
 * `min`..`max` (max below min inverts it). As the desktop PressureToCV: the newest note-on wins,
 * and the value stays where the last note left it. Here an older note takes over again while it
 * is still held. A note without expression reads as the desktop default for the dimension.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/dsp/VoiceExpression.h"

namespace bespoke
{
   namespace wasm
   {

      struct ExpressionCvParams
      {
         float min = 0.0f;
         float max = 1.0f;
      };

      struct ExpressionCvState
      {
         static constexpr int kMaxHeld = 16;
         struct Held
         {
            int noteId = 0;
            int pitch = 0;
            float value = 0.0f;
         };
         Held held[kMaxHeld]{}; // oldest first
         int heldCount = 0;
         /** The output before min / max; pressure stands for whichever dimension this is. */
         dsp::VoiceExpression smoothed;
         bool started = false;
      };

      class ExpressionCvAdapter : public AdapterStorage<ExpressionCvParams, ExpressionCvState>
      {
      public:
         ModuleCategory category() const override { return ModuleCategory::Modulator; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::ModulationSource; }

         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;

      protected:
         /** The dimension this module puts out. */
         virtual float valueOf(const NoteExpression& expression) const = 0;
         /** What a note without expression reads as. */
         virtual float plainNoteValue() const = 0;
      };

   } // namespace wasm
} // namespace bespoke
