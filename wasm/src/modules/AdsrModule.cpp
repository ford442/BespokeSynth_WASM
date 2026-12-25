/**
 * BespokeSynth WASM - ADSR canvas module UI
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <cstdio>

namespace bespoke
{
   namespace wasm
   {
      AdsrModule::AdsrModule(int id)
      : Module(id, "adsr", "ADSR", ModuleCategory::AudioEffect)
      {
         setSize(150, 110);
         mCells.add("legato", "Legato", 86.0f, 73.0f, 60.0f); // right of the release line
      }

      void AdsrModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         Module::render(renderer, offsetX, offsetY, scale);

         float screenX = (mX + offsetX) * scale;
         float screenY = (mY + offsetY) * scale;
         const float contentTop = screenY + (kTitleBarHeight + 14) * scale;
         const float valueFont = UITheme::kValueFontSize * scale;
         const float lineFont = valueFont;
         const float textX = screenX + 10 * scale;

         char line[48];
         snprintf(line, sizeof(line), "A %.0f ms", mAttack);
         drawText(renderer, textX, textBaselineForLine(contentTop, 0, lineFont, scale),
                  line, UITheme::kTextValue, valueFont);
         snprintf(line, sizeof(line), "D %.0f ms", mDecay);
         drawText(renderer, textX, textBaselineForLine(contentTop, 1, lineFont, scale),
                  line, UITheme::kTextSecondary, valueFont);
         snprintf(line, sizeof(line), "S %.0f%%", mSustain * 100.0f);
         drawText(renderer, textX, textBaselineForLine(contentTop, 2, lineFont, scale),
                  line, UITheme::kTextValue, valueFont);
         snprintf(line, sizeof(line), "R %.0f ms", mRelease);
         drawText(renderer, textX, textBaselineForLine(contentTop, 3, lineFont, scale),
                  line, UITheme::kTextSecondary, valueFont);
         mCells.render(renderer, screenX, screenY, scale);
      }

      std::string AdsrModule::controlNameAt(float worldX, float worldY) const
      {
         const std::string cell = mCells.controlNameAt(worldX - mX, worldY - mY);
         if (!cell.empty())
            return cell;
         return textLineControlAt(worldX, worldY, kTitleBarHeight + 14.0f, UITheme::kValueFontSize,
                                  { "attack", "decay", "sustain", "release" });
      }

      void AdsrModule::setControlValue(const std::string& name, float value)
      {
         if (name == "attack")
            mAttack = value;
         else if (name == "decay")
            mDecay = value;
         else if (name == "sustain")
            mSustain = value;
         else if (name == "release")
            mRelease = value;
         else
            mCells.set(name, value);
      }

      float AdsrModule::getControlValue(const std::string& name) const
      {
         if (name == "attack")
            return mAttack;
         if (name == "decay")
            return mDecay;
         if (name == "sustain")
            return mSustain;
         if (name == "release")
            return mRelease;
         float value = 0.0f;
         return mCells.get(name, value) ? value : 0.0f;
      }

      bool AdsrModule::handleMouseDown(float worldX, float worldY)
      {
         return mCells.mouseDown(worldX - mX, worldY - mY);
      }

      bool AdsrModule::handleMouseDrag(float worldX, float worldY, float dx, float dy)
      {
         (void)worldX;
         (void)worldY;
         (void)dx;
         return mCells.mouseDrag(dy);
      }

      void AdsrModule::handleMouseUp()
      {
         mCells.mouseUp();
      }

   }
}
