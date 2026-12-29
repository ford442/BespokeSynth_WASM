/**
 * BespokeSynth WASM - Scale canvas module
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kKeyHeight = 20.0f;
         constexpr float kLabelHeight = 12.0f;
         constexpr float kHeaderHeight = kKeyHeight + kLabelHeight + 4.0f;

         std::vector<SliderSpec> scaleSpecs()
         {
            std::vector<SliderSpec> specs =
            slidersForType("scale",
                           {
                           { "root", "Root", SliderFormat::Choice, { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" } },
                           { "type", "Scale", SliderFormat::Choice, { "Major", "Minor", "Dorian", "Mixolydian", "Pentatonic", "Blues", "Chromatic" } },
                           });
            // UI-only controls (Float in the table) that have always been cut to whole values.
            for (SliderSpec& spec : specs)
               spec.truncates = true;
            return specs;
         }
      }

      ScaleModule::ScaleModule(int id)
      : SliderPanelModule(id, "scale", "Scale", ModuleCategory::Other, scaleSpecs(), 180.0f, kHeaderHeight)
      {
         fillEqualTemperament(mTuningTable);
      }

      void ScaleModule::setStringProperty(const std::string& name, const std::string& value)
      {
         if (name == "scl")
            mScl = value;
         else if (name == "kbm")
            mKbm = value;
         else if (name == "sclName")
            mSclName = value;
         else if (name == "kbmName")
            mKbmName = value;
         else
            return;
         if (name == "scl" || name == "kbm")
            rebuildTuning();
      }

      std::string ScaleModule::getStringProperty(const std::string& name) const
      {
         if (name == "scl")
            return mScl;
         if (name == "kbm")
            return mKbm;
         if (name == "sclName")
            return mSclName;
         if (name == "kbmName")
            return mKbmName;
         if (name == "tuningError")
            return mTuningError;
         if (name == "tuningDescription")
            return mTuningDescription;
         return {};
      }

      std::vector<std::string> ScaleModule::stringPropertyNames() const
      {
         // Only non-empty values serialize, so 12-TET patches stay unchanged.
         std::vector<std::string> names;
         if (!mScl.empty())
            names.insert(names.end(), { "scl", "sclName" });
         if (!mKbm.empty())
            names.insert(names.end(), { "kbm", "kbmName" });
         return names;
      }

      void ScaleModule::rebuildTuning()
      {
         mCustomTuning = false;
         mTuningDegrees = 12;
         mTuningDescription.clear();
         mTuningError.clear();
         if (mScl.empty() && mKbm.empty())
         {
            fillEqualTemperament(mTuningTable);
            return;
         }

         const TuningParseResult result = buildTuningTable(mScl, mKbm, mTuningTable);
         if (!result.ok)
         {
            mTuningError = result.error;
            printf("ScaleModule: tuning rejected: %s\n", result.error.c_str());
            return;
         }

         mCustomTuning = true;
         mTuningDegrees = result.scaleCount;
         mTuningDescription = result.description;
      }

      void ScaleModule::renderHeaderArea(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float x = (mX + offsetX + kSidePad) * scale;
         const float y = (mY + offsetY + headerTop()) * scale;
         const float step = headerWidth() / 12.0f * scale;
         const float keyH = kKeyHeight * scale;
         const int root = static_cast<int>(getControlValue("root"));
         for (int i = 0; i < 12; i++)
         {
            const bool isBlack = (i == 1 || i == 3 || i == 6 || i == 8 || i == 10);
            if (i == root)
               renderer.fillColor(UITheme::kAccentCyan);
            else if (isBlack)
               renderer.fillColor(Color(0.15f, 0.15f, 0.17f, 1.0f)); // piano keys, in every theme
            else
               renderer.fillColor(Color(0.85f, 0.85f, 0.87f, 1.0f));
            renderer.rect(x + static_cast<float>(i) * step, y, step - 1.0f * scale, isBlack ? keyH * 0.6f : keyH);
            renderer.fill();
         }

         // Under the keys: the Scala file when one is loaded, else the hint.
         char tuningLabel[48];
         if (mCustomTuning)
            snprintf(tuningLabel, sizeof(tuningLabel), "%.28s (%d)",
                     mSclName.empty() ? "Scala" : mSclName.c_str(), mTuningDegrees);
         else if (!mTuningError.empty())
            snprintf(tuningLabel, sizeof(tuningLabel), "Bad .scl - 12-TET");
         else
            snprintf(tuningLabel, sizeof(tuningLabel), "Drop a .scl file");
         const float font = UITheme::kValueFontSize * scale;
         drawText(renderer, x, textBaselineCentered(y + keyH + kLabelHeight * 0.5f * scale, font), tuningLabel,
                  mCustomTuning ? UITheme::kTextValue : UITheme::kTextSecondary, font);
      }

      std::string ScaleModule::controlNameAt(float worldX, float worldY) const
      {
         // The keyboard shows the root.
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x >= 0.0f && x <= headerWidth() && y >= 0.0f && y <= kKeyHeight)
            return "root";
         return SliderPanelModule::controlNameAt(worldX, worldY);
      }

   } // namespace wasm
} // namespace bespoke
