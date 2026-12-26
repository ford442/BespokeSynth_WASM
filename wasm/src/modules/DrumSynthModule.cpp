/**
 * BespokeSynth WASM - Drum synth canvas UI
 */

#include "BespokeWasm/modules/DrumSynthModule.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/adapters/DrumSynthModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kButtonHeight = 16.0f;
         constexpr float kButtonsHeight = kButtonHeight + 6.0f;
         constexpr const char* kPadNames[kDrumSynthPads] = { "0", "1", "2", "3", "4", "5", "6", "7" };

         /** The pad a control belongs to (its name ends in the pad number); -1 for shared ones. */
         int padOf(const char* name)
         {
            const size_t length = std::strlen(name);
            if (length == 0 || name[length - 1] < '0' || name[length - 1] > '9')
               return -1;
            return name[length - 1] - '0';
         }

         std::vector<SliderSpec> padSpecs(ParamTable params, int pad)
         {
            std::vector<SliderSpec> specs;
            for (const SliderSpec& spec : slidersFromParams(params))
            {
               const int owner = padOf(spec.name);
               if (owner < 0 || owner == pad)
                  specs.push_back(spec);
            }
            return specs;
         }
      }

      DrumSynthModule::DrumSynthModule(int id, const WasmModuleAdapter& adapter)
      : SliderPanelModule(id, adapter.typeId(), adapter.displayName(), adapter.category(),
                          padSpecs(adapter.paramTable(), 0), 190.0f, kButtonsHeight)
      , mParams(adapter.paramTable())
      {
         for (const ParamDescriptor& param : mParams)
            mAll[param.name] = { param.defaultValue, param.minValue, param.maxValue };
         mPad = 0;
      }

      void DrumSynthModule::showPad(int pad)
      {
         if (pad == mPad || pad < 0 || pad >= kDrumSynthPads)
            return;
         for (size_t row = 0; row < mSpecs.size(); ++row)
            mAll[mSpecs[row].name].value = mValues[row];
         mPad = pad;
         mSpecs = padSpecs(mParams, pad);
         mValues.clear();
         for (const SliderSpec& spec : mSpecs)
            mValues.push_back(mAll[spec.name].value);
         mDragRow = -1;
         layoutCells();
      }

      void DrumSynthModule::setControlValue(const std::string& name, float value)
      {
         const auto it = mAll.find(name);
         if (it == mAll.end())
            return;
         it->second.value = std::max(it->second.min, std::min(it->second.max, value));
         SliderPanelModule::setControlValue(name, value);
      }

      float DrumSynthModule::getControlValue(const std::string& name) const
      {
         for (const SliderSpec& spec : mSpecs)
         {
            if (name == spec.name)
               return SliderPanelModule::getControlValue(name);
         }
         const auto it = mAll.find(name);
         return it == mAll.end() ? 0.0f : it->second.value;
      }

      bool DrumSynthModule::controlRange(const std::string& name, float& minValue, float& maxValue) const
      {
         const auto it = mAll.find(name);
         if (it == mAll.end())
            return false;
         minValue = it->second.min;
         maxValue = it->second.max;
         return true;
      }

      int DrumSynthModule::padAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - buttonsTop();
         const float width = mWidth - 2.0f * kSidePad;
         if (x < 0.0f || x >= width || y < 0.0f || y >= kButtonHeight)
            return -1;
         return static_cast<int>(x / width * kDrumSynthPads);
      }

      bool DrumSynthModule::handleMouseDown(float worldX, float worldY)
      {
         const int pad = padAt(worldX, worldY);
         if (pad < 0)
            return SliderPanelModule::handleMouseDown(worldX, worldY);
         showPad(pad);
         return true;
      }

      void DrumSynthModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         SliderPanelModule::render(renderer, offsetX, offsetY, scale);
         const float left = (mX + offsetX + kSidePad) * scale;
         const float top = (mY + offsetY + buttonsTop()) * scale;
         const float cell = (mWidth - 2.0f * kSidePad) / kDrumSynthPads * scale;
         const float font = UITheme::kValueFontSize * scale;
         for (int pad = 0; pad < kDrumSynthPads; ++pad)
         {
            const float x = left + static_cast<float>(pad) * cell;
            renderer.fillColor(pad == mPad ? Color(0.8f, 0.5f, 0.2f, 1.0f) : Color(0.22f, 0.22f, 0.25f, 1.0f));
            renderer.rect(x + 1.0f * scale, top, cell - 2.0f * scale, kButtonHeight * scale);
            renderer.fill();
            drawText(renderer, x + cell * 0.38f, textBaselineCentered(top + kButtonHeight * 0.5f * scale, font),
                     kPadNames[pad], UITheme::kTextPrimary, font);
         }
      }

   } // namespace wasm
} // namespace bespoke
