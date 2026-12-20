/**
 * BespokeSynth WASM - EQ canvas UI (sliders and response curve)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/adapters/EqModuleAdapter.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WidgetPainter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      EqModule::EqModule(int id, std::vector<SliderSpec> specs, ParamTable params)
      : SliderPanelModule(id, "eq", "EQ", ModuleCategory::AudioEffect, std::move(specs), 180.0f, kCurveHeight + 6.0f)
      , mParams(params)
      {
      }

      void EqModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         SliderPanelModule::render(renderer, offsetX, offsetY, scale);
         EqParams params;
         for (const ParamDescriptor& param : mParams)
            writeParam(&params, param, getControlValue(param.name));
         float curve[kPoints];
         for (int i = 0; i < kPoints; ++i)
         {
            // 20 Hz .. 20 kHz, log-spaced.
            const float freq = 20.0f * std::pow(1000.0f, static_cast<float>(i) / static_cast<float>(kPoints - 1));
            curve[i] = EqModuleAdapter::responseDb(params, freq, kDisplayRate);
         }
         const float x = (mX + offsetX + kSidePad) * scale;
         const float y = (mY + offsetY + slidersTop() - kCurveHeight - 6.0f) * scale;
         WidgetPainter(renderer).drawResponseCurve(x, y, (mWidth - 2.0f * kSidePad) * scale, kCurveHeight * scale,
                                                   curve, kPoints, kRangeDb, UITheme::kAccentCyan);
      }

   } // namespace wasm
} // namespace bespoke
