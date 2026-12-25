/**
 * BespokeSynth WASM - Pressure to CV adapter
 *
 * Per-note pressure (MPE channel pressure, a pen on the on-screen keyboard) as a modulation output.
 * A note without expression reads 0.5, ModulationParameters::kDefaultPressure on the desktop.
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

      class PressureToCvModuleAdapter : public ExpressionCvAdapter
      {
      public:
         const char* typeId() const override { return "pressuretocv"; }
         const char* displayName() const override { return "Pressure to CV"; }

         ParamTable paramTable() const override;

      protected:
         float valueOf(const NoteExpression& expression) const override { return expression.pressure; }
         float plainNoteValue() const override { return 0.5f; }
      };

   } // namespace wasm
} // namespace bespoke
