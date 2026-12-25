/**
 * BespokeSynth WASM - Pressure and slide rows of the hand-drawn synth panels
 *
 * The oscillator and the sampler draw their own UI; this is their pressureTarget /
 * pressureAmount / slideTarget / slideAmount controls as two small cells ("Press Cutoff").
 * A click on a cell steps its target, a vertical drag sets its amount, shown as the
 * underline's length. Synths with a slider panel list the same controls as rows instead.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Renderer2D.h"
#include <string>

namespace bespoke
{
   namespace wasm
   {

      class ExpressionControls
      {
      public:
         enum Cell
         {
            None = -1,
            Pressure = 0,
            Slide = 1,
         };

         static constexpr float kCellWidth = 66.0f;
         static constexpr float kCellHeight = 13.0f;

         /** False when `name` is not one of the four controls. */
         bool set(const std::string& name, float value);
         bool get(const std::string& name, float& value) const;

         /** Top-left corner of a cell, in the module's own coordinates. */
         void place(Cell cell, float x, float y);
         void render(Renderer2D& renderer, float screenX, float screenY, float scale) const;

         Cell cellAt(float localX, float localY) const;
         std::string controlNameAt(float localX, float localY) const;

         bool mouseDown(float localX, float localY);
         bool mouseDrag(float dy);
         void mouseUp();

      private:
         struct Dimension
         {
            float x = 0.0f;
            float y = 0.0f;
            int target = 0;
            float amount = 1.0f;
         };
         Dimension mCells[2];
         Cell mActive = None;
         float mDragged = 0.0f;
      };

   } // namespace wasm
} // namespace bespoke
