/**
 * BespokeSynth WASM - Generic slider-panel canvas UI
 *
 * The one panel every control module is built on. Each control is the widget its
 * descriptor asks for (ParamWidget): a slider, a knob, a switch, a stepped
 * selector or half of an XY pad. A slider or selector row has the name and value
 * on a line of their own over the track, so neither is ever under the fill or
 * the thumb. Rows, switches and selectors take a row each (two columns when a
 * panel is long); knobs fill a grid. The widgets sit below the port column so
 * labels never overlap cables, and below the subclass's header display.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Module.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <cstdint>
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
         GainDb, // linear 0..1 gain shown in dB
         Seconds, // value in seconds shown as ms
         HertzFine, // two decimals (LFO rates)
         Bpm, // one decimal
         Cents, // whole cents shown, any value kept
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
         /** Whole values are cut (the engine's ParamKind::Int reads them so), not rounded. */
         bool truncates = false;
         /** In a two-column panel: the right column starts at this row. */
         bool newColumn = false;
      };

      /** How one control is shown; range, default and widget come from its ParamDescriptor. */
      struct SliderUi
      {
         const char* name = "";
         const char* label = "";
         SliderFormat format = SliderFormat::Percent;
         std::vector<const char*> choices{};
         bool logarithmic = false;
         bool newColumn = false;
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

      /** Marks the rows of `specs` whose descriptor is ParamKind::Int (SliderSpec::truncates). */
      void truncateIntegers(std::vector<SliderSpec>& specs, ParamTable params);

      /** The control table of module type `type`; empty for an unknown one. */
      ParamTable paramsOfType(const char* type);

      /** slidersFromParams for `type`'s table, with truncateIntegers applied. */
      std::vector<SliderSpec> slidersForType(const char* type, std::initializer_list<SliderUi> ui);

      /**
       * Black or white, whichever contrasts more with `fill` (at least 4.5:1 against any colour),
       * for text drawn over a button.
       */
      Color textOnFill(const Color& fill);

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
         bool controlTrack(const std::string& name, float& x, float& y, float& w, float& h) const override;
         float controlPosition(const std::string& name, float value) const override;

         /** A row: the label and value, the track under them, and under that the modulation mark. */
         static constexpr float kRowHeight = 18.0f;
         static constexpr float kRowStep = 21.0f;
         static constexpr float kTextHeight = 10.0f;
         static constexpr float kTrackTop = 10.0f;
         static constexpr float kTrackHeight = 5.0f;
         static constexpr float kSwitchWidth = 22.0f;
         static constexpr float kSwitchHeight = 11.0f;
         /** A panel with more rows than this takes two columns. */
         static constexpr int kMaxSingleColumnRows = 12;
         static constexpr float kTwoColumnWidth = 260.0f;
         static constexpr float kColumnGap = UITheme::kSpaceLg;
         static constexpr float kSidePad = UITheme::kSpaceLg;
         /** A knob's grid cell: the knob, then its label and its value. */
         static constexpr float kKnobCellMinWidth = 44.0f;
         static constexpr float kKnobCellHeight = 46.0f;
         static constexpr float kKnobRadius = 11.0f;
         static constexpr float kKnobTop = 4.0f; // above the knob: room for its modulation ring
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

         /** A toggle's switch inside its row, in the module's own coordinates. */
         static void switchRect(const Cell& cell, float& x, float& y, float& w, float& h);

      protected:
         /** Whether row `row` is shown now; a hidden one takes no space. Call relayoutIfShownChanged. */
         virtual bool rowShown(int row) const
         {
            (void)row;
            return true;
         }
         /** A control drawn in a subclass's header display, in the module's own coordinates. */
         virtual bool headerControlRect(const std::string& name, float& x, float& y, float& w, float& h) const
         {
            (void)name;
            (void)x;
            (void)y;
            (void)w;
            (void)h;
            return false;
         }
         /** The mark under the title bar while the module has a phase; false when the header shows it. */
         virtual bool showsPhaseStrip() const { return true; }
         /** Lays out again when rowShown answers differently for any row. */
         void relayoutIfShownChanged();
         /** Draws the header display; called after the rows. */
         virtual void renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
         {
            (void)renderer;
            (void)offsetX;
            (void)offsetY;
            (void)scale;
         }
         /** The row index of control `name`, or -1. */
         int rowOf(const std::string& name) const;
         float slidersTop() const;
         /** Where the header display starts (module coordinates), and how wide it is. */
         float headerTop() const { return slidersTop() - mHeaderHeight; }
         float headerWidth() const { return mWidth - 2.0f * kSidePad; }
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

      private:
         uint64_t shownMask() const;
         uint64_t mShownMask = ~uint64_t{ 0 };
      };

   } // namespace wasm
} // namespace bespoke
