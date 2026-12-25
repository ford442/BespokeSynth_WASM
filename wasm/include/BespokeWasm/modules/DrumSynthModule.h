/**
 * BespokeSynth WASM - Drum synth canvas UI
 *
 * Eight pad buttons over the sliders of the chosen pad (and the master volume). Every
 * pad's controls are saved and sent like any slider; the panel only shows one at a time.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/SliderPanelModule.h"

#include <map>
#include <string>

namespace bespoke
{
   namespace wasm
   {
      class DrumSynthModule : public SliderPanelModule
      {
      public:
         DrumSynthModule(int id, const WasmModuleAdapter& adapter);

         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         bool handleMouseDown(float worldX, float worldY) override;

         int selectedPad() const { return mPad; }

      private:
         struct Value
         {
            float value;
            float min;
            float max;
         };

         void showPad(int pad);
         /** The pad button at a world position, or -1. */
         int padAt(float worldX, float worldY) const;
         float buttonsTop() const { return slidersTop() - mHeaderHeight; }

         std::map<std::string, Value> mAll; // every control; the visible rows are the fresh copy
         ParamTable mParams;
         int mPad = -1;
      };

   } // namespace wasm
} // namespace bespoke
