/**
 * BespokeSynth WASM - Generic slider-panel canvas UI
 *
 * Shared UI for adapters whose controls are a flat list of ranged values
 * (mixer, compressor, chorus, waveshaper, clock divider). Each control is the
 * widget its descriptor asks for (ParamWidget): a bar labelled with the name
 * and formatted value, a knob, a switch, a stepped selector or half of an XY
 * pad. Bars, switches and selectors take a row each; knobs fill a grid. The
 * widgets sit below the port column so labels never overlap cables.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Module.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <initializer_list>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      enum class SliderFormat
      {
         Percent, // 0..1 shown as %
         Decimal, // two decimals
         Integer, // snapped to whole numbers
         Decibels, // value already in dB
         Hertz,
         Millis,
         Ratio, // "4.0:1"
         Choice, // snapped index into choices
         Pan, // 0..1 shown as L100 / C / R100
      };

      struct SliderSpec
      {
         const char* name = "";
         const char* label = "";
         float minValue = 0.0f;
         float maxValue = 1.0f;
         float defaultValue = 0.0f;
         SliderFormat format = SliderFormat::Percent;
         std::vector<const char*> choices{};
         /** Equal drag distance per octave / decade (frequencies). Requires minValue > 0. */
         bool logarithmic = false;
         /** Auto: a Selector for a Choice, a Slider otherwise (slidersFromParams resolves a Bool to a Toggle). */
         ParamWidget widget = ParamWidget::Auto;
      };

      /** How one control is shown; range, default and widget come from its ParamDescriptor. */
      struct SliderUi
      {
         const char* name = "";
         const char* label = "";
         SliderFormat format = SliderFormat::Percent;
         std::vector<const char*> choices{};
         bool logarithmic = false;
      };

      /**
       * Slider rows for `ui`, in that order, with min / max / default from the descriptor of the
       * same name in `params`, so the adapter's table stays the one source of ranges.
       */
      std::vector<SliderSpec> slidersFromParams(ParamTable params, std::initializer_list<SliderUi> ui);

      /**
       * One row per control of `params`, in table order, entirely from the descriptors (label,
       * display, choices, logarithmic); ParamDisplay::Hidden controls are left out. This is the
       * UI of a type with no entry in the UI factories (createGeneratedPanel).
       */
      std::vector<SliderSpec> slidersFromParams(ParamTable params);

      class SliderPanelModule : public Module
      {
      public:
         SliderPanelModule(int id,
                           const std::string& type,
                           const std::string& name,
                           ModuleCategory category,
                           std::vector<SliderSpec> specs,
                           float width = 170.0f,
                           float headerHeight = 0.0f);

         void render(Renderer2D& renderer, float offsetX, float offsetY, float scale) override;
         void setControlValue(const std::string& name, float value) override;
         float getControlValue(const std::string& name) const override;
         bool handleMouseDown(float worldX, float worldY) override;
         bool handleMouseDrag(float worldX, float worldY, float dx, float dy) override;
         void handleMouseUp() override;
         std::string controlNameAt(float worldX, float worldY) const override;
         bool controlRect(const std::string& name, float& x, float& y, float& w, float& h) const override;
         bool controlRange(const std::string& name, float& minValue, float& maxValue) const override;
         bool controlKnob(const std::string& name, float& cx, float& cy, float& radius) const override;

         static constexpr float kRowHeight = 14.0f;
         static constexpr float kRowStep = 18.0f;
         static constexpr float kSidePad = UITheme::kSpaceLg;
         /** A knob's grid cell: the knob, then its label and its value. */
         static constexpr float kKnobCellMinWidth = 44.0f;
         static constexpr float kKnobCellHeight = 46.0f;
         static constexpr float kKnobRadius = 11.0f;
         /** World px of vertical drag that take a knob over its whole range. */
         static constexpr float kKnobDragRange = 120.0f;
         static constexpr float kXYPadMaxSize = 96.0f;
         static constexpr float kXYCaptionHeight = 14.0f;

         /** Where one widget sits, in the module's own coordinates. */
         struct Cell
         {
            int spec = -1;
            int specY = -1; // XY: the control up the pad
            ParamWidget widget = ParamWidget::Slider;
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
         };
         /** The widgets as laid out (tests and subclasses). */
         const std::vector<Cell>& cells() const { return mCells; }

      protected:
         float slidersTop() const;
         /** Index of the control under a world point (an XY pad answers its across control), or -1. */
         int rowAt(float worldX, float worldY) const;
         /** Sets control `row` from a pointer at world (x, y), as its widget reads it. */
         void setFromPointer(int row, float worldX, float worldY);
         float snap(int row, float value) const;
         void formatValue(int row, char* buf, size_t len) const;
         /** Lays the widgets out from mSpecs and sizes the module; call after changing mSpecs. */
         void layoutCells();
         /** 0..1 along the control's range (log controls by octave), and back. */
         float positionOf(int row, float value) const;
         float valueAt(int row, float position) const;
         const Cell* cellAt(float worldX, float worldY) const;
         const Cell* cellOf(int row) const;

         std::vector<SliderSpec> mSpecs;
         std::vector<float> mValues;
         std::vector<Cell> mCells;
         int mDragRow = -1;
         float mDragStartY = 0.0f; // a knob drag: where it began
         float mDragStartPosition = 0.0f;
         /** Space a subclass draws in between the ports and the first slider (a waveform). */
         float mHeaderHeight = 0.0f;
      };

   } // namespace wasm
} // namespace bespoke
