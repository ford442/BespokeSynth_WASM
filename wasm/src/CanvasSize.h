#pragma once

#include "BespokeWasm/GpuContextUtils.h"
#include <emscripten/html5.h>

namespace bespoke::wasm
{
   inline double currentDevicePixelRatio()
   {
      const double dpr = emscripten_get_device_pixel_ratio();
      return dpr > 0.0 ? dpr : 1.0;
   }

   inline CanvasCssSize currentCanvasCssSize(const char* selector, int fallbackWidth, int fallbackHeight)
   {
      double width = 0.0, height = 0.0;
      const bool ok = emscripten_get_element_css_size(selector, &width, &height) == EMSCRIPTEN_RESULT_SUCCESS;
      return canvasCssSize(ok, width, height, fallbackWidth, fallbackHeight);
   }
}
