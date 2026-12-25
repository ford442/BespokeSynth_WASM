/**
 * BespokeSynth WASM - Small text controls for the hand-drawn module panels
 *
 * A cell shows one parameter as "Label value". A vertical drag sets it over its whole range; a click
 * on a whole-number parameter steps it and wraps around. Ranges, defaults and units come from the
 * adapter's ParamDescriptor, so a cell can only hold what the engine accepts.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/WasmParams.h"
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      class PanelCells
      {
      public:
         static constexpr float kCellHeight = 12.0f;

         explicit PanelCells(const char* moduleType);

         /** Adds the parameter `name` with its top-left corner at (x, y) in the module's coordinates. */
         void add(const char* name, const char* label, float x, float y, float width);
         /** A hidden cell keeps its value but is neither drawn nor hit. */
         void setVisible(const std::string& name, bool visible);

         /** False when no cell holds `name`. */
         bool set(const std::string& name, float value);
         bool get(const std::string& name, float& value) const;

         void render(Renderer2D& renderer, float screenX, float screenY, float scale) const;
         std::string controlNameAt(float localX, float localY) const;

         bool mouseDown(float localX, float localY);
         bool mouseDrag(float dy);
         void mouseUp();

      private:
         struct Cell
         {
            const ParamDescriptor* param;
            const char* label;
            float x;
            float y;
            float width;
            float value;
            bool visible = true;

            bool wholeNumber() const { return param->kind != ParamKind::Float; }
         };

         int cellAt(float localX, float localY) const;
         const Cell* find(const std::string& name) const;

         ParamTable mParams;
         std::vector<Cell> mCells;
         int mActive = -1;
         float mDragged = 0.0f;
         float mDragStart = 0.0f; // the value the drag began at, as a part of the range
      };

   } // namespace wasm
} // namespace bespoke
