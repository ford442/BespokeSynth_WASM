/**
 * BespokeSynth WASM - Themes: the presets, and the slots the host can override
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/Theme.h"
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr int kSlots = static_cast<int>(ThemeColorId::Count);

         struct Rgba
         {
            float r, g, b, a;
         };

         // One row per ThemeColorId, in id order.
         constexpr Rgba kDark[kSlots] = {
            { 0.04f, 0.04f, 0.05f, 1.0f }, // BgDark
            { 0.10f, 0.10f, 0.12f, 0.96f }, // BgPanel
            { 0.18f, 0.18f, 0.20f, 1.0f }, // BgTrack
            { 0.14f, 0.14f, 0.16f, 1.0f }, // BgElevated
            { 0.92f, 0.93f, 0.95f, 1.0f }, // TextPrimary
            { 0.65f, 0.66f, 0.70f, 1.0f }, // TextSecondary
            { 0.55f, 0.90f, 1.00f, 1.0f }, // TextValue
            { 0.00f, 0.88f, 1.00f, 1.0f }, // AccentCyan
            { 1.00f, 0.31f, 0.85f, 1.0f }, // AccentMagenta
            { 1.00f, 0.75f, 0.25f, 1.0f }, // AccentAmber
            { 0.35f, 0.85f, 0.55f, 1.0f }, // AccentGreen
            { 0.22f, 0.22f, 0.24f, 1.0f }, // KnobBg
            { 0.75f, 0.76f, 0.78f, 1.0f }, // KnobFg
            { 0.95f, 0.96f, 0.98f, 1.0f }, // KnobIndicator
            { 0.45f, 0.46f, 0.48f, 1.0f }, // KnobRim
            { 0.09f, 0.09f, 0.10f, 1.0f }, // CanvasBg
            { 0.20f, 0.20f, 0.22f, 0.5f }, // CanvasGrid
            { 0.10f, 0.10f, 0.12f, 1.0f }, // ToolbarBg
            { 0.30f, 0.30f, 0.35f, 1.0f }, // ToolbarBorder
            { 0.16f, 0.16f, 0.18f, 0.95f }, // ModuleBody
            { 0.35f, 0.35f, 0.40f, 1.0f }, // ModuleBorder
            { 0.20f, 0.20f, 0.22f, 1.0f }, // SliderTrack
            { 0.80f, 0.50f, 0.20f, 0.85f }, // SliderFill
            { 0.000f, 0.447f, 0.698f, 1.0f }, // CatInstrument
            { 0.800f, 0.475f, 0.655f, 1.0f }, // CatNoteEffect
            { 0.000f, 0.620f, 0.451f, 1.0f }, // CatSynth
            { 0.835f, 0.369f, 0.000f, 1.0f }, // CatAudioEffect
            { 0.941f, 0.894f, 0.259f, 1.0f }, // CatModulator
            { 0.337f, 0.706f, 0.914f, 1.0f }, // CatPulse
            { 0.376f, 0.376f, 0.416f, 1.0f }, // CatOther
            { 1.00f, 0.30f, 0.32f, 1.0f }, // Record
            { 0.40f, 0.78f, 1.00f, 1.0f }, // Selection
         };

         // The desktop app: mid-grey canvas, translucent black panels, its category colours.
         constexpr Rgba kClassic[kSlots] = {
            { 0.10f, 0.10f, 0.10f, 1.0f }, // BgDark
            { 0.08f, 0.08f, 0.08f, 0.92f }, // BgPanel
            { 0.24f, 0.24f, 0.24f, 1.0f }, // BgTrack
            { 0.20f, 0.20f, 0.20f, 1.0f }, // BgElevated
            { 1.00f, 1.00f, 1.00f, 1.0f }, // TextPrimary
            { 0.72f, 0.72f, 0.72f, 1.0f }, // TextSecondary
            { 1.00f, 1.00f, 1.00f, 1.0f }, // TextValue
            { 0.31f, 0.67f, 1.00f, 1.0f }, // AccentCyan
            { 1.00f, 0.47f, 0.78f, 1.0f }, // AccentMagenta
            { 1.00f, 0.65f, 0.27f, 1.0f }, // AccentAmber
            { 0.24f, 0.82f, 0.35f, 1.0f }, // AccentGreen
            { 0.26f, 0.26f, 0.26f, 1.0f }, // KnobBg
            { 0.80f, 0.80f, 0.80f, 1.0f }, // KnobFg
            { 1.00f, 1.00f, 1.00f, 1.0f }, // KnobIndicator
            { 0.50f, 0.50f, 0.50f, 1.0f }, // KnobRim
            { 0.20f, 0.20f, 0.20f, 1.0f }, // CanvasBg
            { 0.30f, 0.30f, 0.30f, 0.5f }, // CanvasGrid
            { 0.13f, 0.13f, 0.13f, 1.0f }, // ToolbarBg
            { 0.36f, 0.36f, 0.36f, 1.0f }, // ToolbarBorder
            { 0.06f, 0.06f, 0.06f, 0.86f }, // ModuleBody
            { 0.52f, 0.52f, 0.52f, 1.0f }, // ModuleBorder
            { 0.24f, 0.24f, 0.24f, 1.0f }, // SliderTrack
            { 0.46f, 0.46f, 0.46f, 0.90f }, // SliderFill
            { 0.78f, 0.35f, 1.00f, 1.0f }, // CatInstrument
            { 1.00f, 0.65f, 0.27f, 1.0f }, // CatNoteEffect
            { 0.24f, 0.82f, 0.35f, 1.0f }, // CatSynth
            { 0.31f, 0.67f, 1.00f, 1.0f }, // CatAudioEffect
            { 1.00f, 0.47f, 0.78f, 1.0f }, // CatModulator
            { 1.00f, 0.94f, 0.31f, 1.0f }, // CatPulse
            { 0.55f, 0.55f, 0.55f, 1.0f }, // CatOther
            { 0.90f, 0.20f, 0.20f, 1.0f }, // Record
            { 0.40f, 0.78f, 1.00f, 1.0f }, // Selection
         };

         constexpr Rgba kHighContrast[kSlots] = {
            { 0.00f, 0.00f, 0.00f, 1.0f }, // BgDark
            { 0.00f, 0.00f, 0.00f, 1.0f }, // BgPanel
            { 0.25f, 0.25f, 0.25f, 1.0f }, // BgTrack
            { 0.12f, 0.12f, 0.12f, 1.0f }, // BgElevated
            { 1.00f, 1.00f, 1.00f, 1.0f }, // TextPrimary
            { 0.90f, 0.90f, 0.90f, 1.0f }, // TextSecondary
            { 1.00f, 1.00f, 0.40f, 1.0f }, // TextValue
            { 0.20f, 1.00f, 1.00f, 1.0f }, // AccentCyan
            { 1.00f, 0.50f, 1.00f, 1.0f }, // AccentMagenta
            { 1.00f, 0.80f, 0.20f, 1.0f }, // AccentAmber
            { 0.30f, 1.00f, 0.50f, 1.0f }, // AccentGreen
            { 0.00f, 0.00f, 0.00f, 1.0f }, // KnobBg
            { 1.00f, 1.00f, 1.00f, 1.0f }, // KnobFg
            { 1.00f, 1.00f, 0.40f, 1.0f }, // KnobIndicator
            { 1.00f, 1.00f, 1.00f, 1.0f }, // KnobRim
            { 0.00f, 0.00f, 0.00f, 1.0f }, // CanvasBg
            { 0.45f, 0.45f, 0.45f, 0.7f }, // CanvasGrid
            { 0.00f, 0.00f, 0.00f, 1.0f }, // ToolbarBg
            { 1.00f, 1.00f, 1.00f, 1.0f }, // ToolbarBorder
            { 0.00f, 0.00f, 0.00f, 1.0f }, // ModuleBody
            { 1.00f, 1.00f, 1.00f, 1.0f }, // ModuleBorder
            { 0.25f, 0.25f, 0.25f, 1.0f }, // SliderTrack
            { 0.00f, 0.55f, 1.00f, 1.0f }, // SliderFill
            // The categories as in Dark: that palette is the one measured for colour-blind users.
            { 0.000f, 0.447f, 0.698f, 1.0f }, // CatInstrument
            { 0.800f, 0.475f, 0.655f, 1.0f }, // CatNoteEffect
            { 0.000f, 0.620f, 0.451f, 1.0f }, // CatSynth
            { 0.835f, 0.369f, 0.000f, 1.0f }, // CatAudioEffect
            { 0.941f, 0.894f, 0.259f, 1.0f }, // CatModulator
            { 0.337f, 0.706f, 0.914f, 1.0f }, // CatPulse
            { 0.376f, 0.376f, 0.416f, 1.0f }, // CatOther
            { 1.00f, 0.25f, 0.25f, 1.0f }, // Record
            { 0.40f, 0.85f, 1.00f, 1.0f }, // Selection
         };

         const Rgba* presetTable(ThemePreset preset)
         {
            switch (preset)
            {
               case ThemePreset::ClassicBespoke:
                  return kClassic;
               case ThemePreset::HighContrast:
                  return kHighContrast;
               default:
                  return kDark;
            }
         }

         ThemePreset sActivePreset = ThemePreset::Dark;
      }

      Color* themeColor(ThemeColorId id)
      {
         using namespace UITheme;
         switch (id)
         {
            case ThemeColorId::BgDark: return &kBgDark;
            case ThemeColorId::BgPanel: return &kBgPanel;
            case ThemeColorId::BgTrack: return &kBgTrack;
            case ThemeColorId::BgElevated: return &kBgElevated;
            case ThemeColorId::TextPrimary: return &kTextPrimary;
            case ThemeColorId::TextSecondary: return &kTextSecondary;
            case ThemeColorId::TextValue: return &kTextValue;
            case ThemeColorId::AccentCyan: return &kAccentCyan;
            case ThemeColorId::AccentMagenta: return &kAccentMagenta;
            case ThemeColorId::AccentAmber: return &kAccentAmber;
            case ThemeColorId::AccentGreen: return &kAccentGreen;
            case ThemeColorId::KnobBg: return &kKnobBg;
            case ThemeColorId::KnobFg: return &kKnobFg;
            case ThemeColorId::KnobIndicator: return &kKnobIndicator;
            case ThemeColorId::KnobRim: return &kKnobRim;
            case ThemeColorId::CanvasBg: return &kCanvasBg;
            case ThemeColorId::CanvasGrid: return &kCanvasGrid;
            case ThemeColorId::ToolbarBg: return &kToolbarBg;
            case ThemeColorId::ToolbarBorder: return &kToolbarBorder;
            case ThemeColorId::ModuleBody: return &kModuleBody;
            case ThemeColorId::ModuleBorder: return &kModuleBorder;
            case ThemeColorId::SliderTrack: return &kSliderTrack;
            case ThemeColorId::SliderFill: return &kSliderFill;
            case ThemeColorId::CatInstrument: return &kCatInstrument;
            case ThemeColorId::CatNoteEffect: return &kCatNoteEffect;
            case ThemeColorId::CatSynth: return &kCatSynth;
            case ThemeColorId::CatAudioEffect: return &kCatAudioEffect;
            case ThemeColorId::CatModulator: return &kCatModulator;
            case ThemeColorId::CatPulse: return &kCatPulse;
            case ThemeColorId::CatOther: return &kCatOther;
            case ThemeColorId::Record: return &kRecord;
            case ThemeColorId::Selection: return &kSelection;
            case ThemeColorId::Count: break;
         }
         return nullptr;
      }

      void applyThemePreset(ThemePreset preset)
      {
         if (preset != ThemePreset::ClassicBespoke && preset != ThemePreset::HighContrast)
            preset = ThemePreset::Dark;
         const Rgba* table = presetTable(preset);
         for (int i = 0; i < kSlots; ++i)
         {
            if (Color* slot = themeColor(static_cast<ThemeColorId>(i)))
               *slot = Color(table[i].r, table[i].g, table[i].b, table[i].a);
         }
         sActivePreset = preset;
      }

      ThemePreset activeThemePreset()
      {
         return sActivePreset;
      }

      void setThemeColor(ThemeColorId id, const Color& color)
      {
         if (Color* slot = themeColor(id))
            *slot = color;
      }

      float themeBorderWidth()
      {
         return sActivePreset == ThemePreset::HighContrast ? 2.0f : 1.0f;
      }

      const Color& categoryColor(ModuleCategory category)
      {
         switch (category)
         {
            case ModuleCategory::Instrument:
               return UITheme::kCatInstrument;
            case ModuleCategory::NoteEffect:
               return UITheme::kCatNoteEffect;
            case ModuleCategory::Synth:
               return UITheme::kCatSynth;
            case ModuleCategory::AudioEffect:
               return UITheme::kCatAudioEffect;
            case ModuleCategory::Modulator:
               return UITheme::kCatModulator;
            case ModuleCategory::Pulse:
               return UITheme::kCatPulse;
            default:
               return UITheme::kCatOther;
         }
      }

      Color readableTextOn(const Color& background)
      {
         // Relative luminance of the (sRGB) colour; 0.36 is where black and white contrast equally.
         const auto linear = [](float c)
         {
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
         };
         const float luminance = 0.2126f * linear(background.r) + 0.7152f * linear(background.g) + 0.0722f * linear(background.b);
         return luminance > 0.36f ? Color(0.05f, 0.05f, 0.07f, 1.0f) : Color(0.97f, 0.97f, 0.98f, 1.0f);
      }

      Color RuntimeTheme::resolve(ThemeColorId id) const
      {
         const int i = static_cast<int>(id);
         if (i < 0 || i >= kSlots)
            return UITheme::kTextPrimary;
         if (active[i])
            return colors[i];
         const Rgba& c = presetTable(preset)[i];
         return Color(c.r, c.g, c.b, c.a);
      }

      void RuntimeTheme::setPreset(ThemePreset newPreset)
      {
         preset = newPreset;
         apply();
      }

      void RuntimeTheme::setColor(ThemeColorId id, const Color& c)
      {
         const int i = static_cast<int>(id);
         if (i < 0 || i >= kSlots)
            return;
         colors[i] = c;
         active[i] = true;
         apply();
      }

      void RuntimeTheme::reset()
      {
         for (bool& slot : active)
            slot = false;
         apply();
      }

      void RuntimeTheme::apply() const
      {
         applyThemePreset(preset);
         for (int i = 0; i < kSlots; ++i)
         {
            if (active[i])
               setThemeColor(static_cast<ThemeColorId>(i), colors[i]);
         }
      }

   } // namespace wasm
} // namespace bespoke
