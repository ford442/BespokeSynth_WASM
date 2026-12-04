#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

namespace bespoke::wasm
{
   inline bool supportsWebGL2Version(int majorVersion)
   {
      return majorVersion >= 3;
   }

   inline int cssPixels(double value)
   {
      if (!std::isfinite(value) || value <= 0.0)
         return 0;
      return std::max(1, static_cast<int>(std::min(value, static_cast<double>(std::numeric_limits<int>::max()))));
   }

   inline int physicalPixels(int logical, double dpr)
   {
      if (!std::isfinite(dpr) || dpr <= 0.0)
         dpr = 1.0;
      if (logical <= 0)
         return 1;
      const double value = static_cast<double>(logical) * dpr;
      if (!std::isfinite(value) || value >= std::numeric_limits<int>::max())
         return std::numeric_limits<int>::max();
      return std::max(1, static_cast<int>(std::round(value)));
   }
}
