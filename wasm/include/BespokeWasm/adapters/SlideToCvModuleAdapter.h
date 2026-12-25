/**
 * BespokeSynth WASM - Slide to CV adapter
 *
 * Per-note slide (MPE CC74, the vertical position on the on-screen keyboard) as a modulation
 * output: the desktop's ModWheelToCV, which reads the same dimension of a note. A note without
 * expression reads 0, ModulationParameters::kDefaultModWheel on the desktop.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/ExpressionCvAdapter.h"

namespace bespoke
{
   namespace wasm
   {

      class SlideToCvModuleAdapter : public ExpressionCvAdapter
      {
      public:
         const char* typeId() const override { return "slidetocv"; }
         const char* displayName() const override { return "Slide to CV"; }

         ParamTable paramTable() const override;

      protected:
         float valueOf(const NoteExpression& expression) const override { return expression.slide; }
         float plainNoteValue() const override { return 0.0f; }
      };

   } // namespace wasm
} // namespace bespoke
