/**
 * BespokeSynth WASM - UI Theme
 * Centralized colors, sizes, and constants for consistent pro-audio visual language
 * 
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/PortTypes.h"
#include "BespokeWasm/Renderer2D.h"

namespace bespoke
{
   namespace wasm
   {

      /**
       * The colours and sizes every panel draws with. The colours are the active theme: they start
       * as Dark and applyThemePreset / setThemeColor (Theme.cpp) change them in place, so drawing
       * code reads UITheme::kName and never asks which theme is on. Read them on the UI thread.
       */
      namespace UITheme
      {

         // === Core Backgrounds (deep dark with subtle depth) ===
         inline Color kBgDark{ 0.04f, 0.04f, 0.05f, 1.0f }; // Near-black canvas
         inline Color kBgPanel{ 0.10f, 0.10f, 0.12f, 0.96f }; // Module/panel body
         inline Color kBgTrack{ 0.18f, 0.18f, 0.20f, 1.0f }; // Slider/knob tracks, inset
         inline Color kBgElevated{ 0.14f, 0.14f, 0.16f, 1.0f }; // Raised elements

         // === Text ===
         inline Color kTextPrimary{ 0.92f, 0.93f, 0.95f, 1.0f };
         inline Color kTextSecondary{ 0.65f, 0.66f, 0.70f, 1.0f };
         inline Color kTextValue{ 0.55f, 0.90f, 1.00f, 1.0f }; // Cyan-ish for live values

         // === Accents (neon / category) ===
         inline Color kAccentCyan{ 0.00f, 0.88f, 1.00f, 1.0f }; // Audio / primary action
         inline Color kAccentMagenta{ 1.00f, 0.31f, 0.85f, 1.0f }; // Modulation / pulse
         inline Color kAccentAmber{ 1.00f, 0.75f, 0.25f, 1.0f };
         inline Color kAccentGreen{ 0.35f, 0.85f, 0.55f, 1.0f };

         // === Knob / Control Materials ===
         inline Color kKnobBg{ 0.22f, 0.22f, 0.24f, 1.0f };
         inline Color kKnobFg{ 0.75f, 0.76f, 0.78f, 1.0f };
         inline Color kKnobIndicator{ 0.95f, 0.96f, 0.98f, 1.0f };
         inline Color kKnobRim{ 0.45f, 0.46f, 0.48f, 1.0f };

         // === Canvas and module chrome ===
         inline Color kCanvasBg{ 0.09f, 0.09f, 0.10f, 1.0f };
         inline Color kCanvasGrid{ 0.20f, 0.20f, 0.22f, 0.5f };
         inline Color kToolbarBg{ 0.10f, 0.10f, 0.12f, 1.0f };
         inline Color kToolbarBorder{ 0.30f, 0.30f, 0.35f, 1.0f };
         inline Color kModuleBody{ 0.16f, 0.16f, 0.18f, 0.95f };
         inline Color kModuleBorder{ 0.35f, 0.35f, 0.40f, 1.0f };
         inline Color kSliderTrack{ 0.20f, 0.20f, 0.22f, 1.0f };
         inline Color kSliderFill{ 0.80f, 0.50f, 0.20f, 0.85f };

         // === Category colours (title bars) ===
         // After Okabe and Ito's palette: each pair also differs in lightness, so the categories
         // stay apart with protanopia, deuteranopia and tritanopia (test_theme measures it).
         inline Color kCatInstrument{ 0.000f, 0.447f, 0.698f, 1.0f }; // blue
         inline Color kCatNoteEffect{ 0.800f, 0.475f, 0.655f, 1.0f }; // reddish purple
         inline Color kCatSynth{ 0.000f, 0.620f, 0.451f, 1.0f }; // bluish green
         inline Color kCatAudioEffect{ 0.835f, 0.369f, 0.000f, 1.0f }; // vermilion
         inline Color kCatModulator{ 0.941f, 0.894f, 0.259f, 1.0f }; // yellow
         inline Color kCatPulse{ 0.337f, 0.706f, 0.914f, 1.0f }; // sky blue
         inline Color kCatOther{ 0.376f, 0.376f, 0.416f, 1.0f };

         inline Color kRecord{ 1.00f, 0.30f, 0.32f, 1.0f }; // armed and recording
         inline Color kSelection{ 0.40f, 0.78f, 1.00f, 1.0f }; // selected modules and notes, and the box that selects

         // === Special states ===
         inline const Color kModRing{ 0.30f, 0.72f, 1.00f, 0.85f }; // Cyan modulation arc
         inline const Color kHoverGlow{ 1.00f, 1.00f, 1.00f, 0.15f };
         inline const Color kDisabled{ 0.40f, 0.40f, 0.42f, 0.6f };

         // === Type scale (px at 1.0 scale): every panel picks from these ===
         inline constexpr float kTitleFontSize = 11.0f; // module titles, toolbar
         inline constexpr float kLabelFontSize = 11.0f;
         inline constexpr float kValueFontSize = 9.5f; // control rows
         inline constexpr float kSmallFontSize = 8.0f; // knob captions, badges

         // === Spacing scale (px at 1.0 scale) ===
         inline constexpr float kSpaceXs = 2.0f;
         inline constexpr float kSpaceSm = 4.0f;
         inline constexpr float kSpaceMd = 6.0f;
         inline constexpr float kSpaceLg = 10.0f; // panel side padding
         inline constexpr float kKnobLabelOffset = 18.0f; // Distance below knob center for label
         inline constexpr float kControlGap = 12.0f; // Breathing room between controls
         inline constexpr float kPanelPadding = 10.0f;
         inline constexpr float kTitleBarHeight = 22.0f; // Matches ModuleCanvas::kTitleBarHeight

      } // namespace UITheme

      /**
       * The theme's colour slots. The numbers are the host's (bespoke_set_theme_color), so new
       * slots go at the end.
       */
      enum class ThemeColorId : int
      {
         BgDark = 0,
         BgPanel = 1,
         BgTrack = 2,
         BgElevated = 3,
         TextPrimary = 4,
         TextSecondary = 5,
         TextValue = 6,
         AccentCyan = 7,
         AccentMagenta = 8,
         AccentAmber = 9,
         AccentGreen = 10,
         KnobBg = 11,
         KnobFg = 12,
         KnobIndicator = 13,
         KnobRim = 14,
         CanvasBg = 15,
         CanvasGrid = 16,
         ToolbarBg = 17,
         ToolbarBorder = 18,
         ModuleBody = 19,
         ModuleBorder = 20,
         SliderTrack = 21,
         SliderFill = 22,
         CatInstrument = 23,
         CatNoteEffect = 24,
         CatSynth = 25,
         CatAudioEffect = 26,
         CatModulator = 27,
         CatPulse = 28,
         CatOther = 29,
         Record = 30,
         Selection = 31,
         Count = 32
      };

      /** The built-in themes (the Settings panel's Theme row). */
      enum class ThemePreset : int
      {
         Dark = 0, // the default
         ClassicBespoke = 1, // the desktop app's greys and category colours
         HighContrast = 2, // black and white with saturated accents and heavier borders
         Count = 3
      };

      /** The UITheme colour a slot names; nullptr for an id out of range. */
      Color* themeColor(ThemeColorId id);
      /** Sets every slot to the preset's colours (dropping single-slot overrides). */
      void applyThemePreset(ThemePreset preset);
      ThemePreset activeThemePreset();
      /** One slot on top of the active preset (bespoke_set_theme_color). */
      void setThemeColor(ThemeColorId id, const Color& color);
      /** Width of module and panel borders in px: heavier in High contrast. */
      float themeBorderWidth();

      /** The category's title-bar colour in the active theme. */
      const Color& categoryColor(ModuleCategory category);
      /** Near-black or near-white, whichever reads better on `background` (title text on a category colour). */
      Color readableTextOn(const Color& background);

      /**
       * The host's theme choice: a preset and the slots overridden on top of it
       * (bespoke_set_theme / bespoke_set_theme_color / bespoke_reset_theme). Every change is
       * applied to UITheme at once.
       */
      struct RuntimeTheme
      {
         ThemePreset preset = ThemePreset::Dark;
         bool active[static_cast<int>(ThemeColorId::Count)] = {};
         Color colors[static_cast<int>(ThemeColorId::Count)] = {};

         /** The slot's colour now: the override, else the preset's. */
         Color resolve(ThemeColorId id) const;
         void setPreset(ThemePreset newPreset);
         void setColor(ThemeColorId id, const Color& c);
         /** Drops the overrides, keeping the preset. */
         void reset();

      private:
         void apply() const;
      };

   } // namespace wasm
} // namespace bespoke
