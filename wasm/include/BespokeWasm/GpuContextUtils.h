#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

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

   struct CanvasCssSize
   {
      int width;
      int height;
      bool usedFallback;
   };

   inline CanvasCssSize canvasCssSize(bool queryOk, double width, double height, int fallbackWidth, int fallbackHeight)
   {
      const int w = queryOk ? cssPixels(width) : 0;
      const int h = queryOk ? cssPixels(height) : 0;
      return w && h ? CanvasCssSize{ w, h, false } : CanvasCssSize{ fallbackWidth, fallbackHeight, true };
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

   /**
    * The surface format to configure. emdawnwebgpu lists navigator.gpu.getPreferredCanvasFormat()
    * first, so a successful query yields formats[0]. A failed query (or an empty list, whose
    * `formats` pointer is not readable) keeps `fallback` instead of reading garbage.
    */
   template <typename Format>
   inline Format chooseSurfaceFormat(bool queryOk, const Format* formats, size_t count, Format fallback)
   {
      if (!queryOk || formats == nullptr || count == 0)
         return fallback;
      return formats[0];
   }

   /**
    * Renderers hold a reference to their context and release GPU objects in their destructor, so
    * the renderer always goes first. Used wherever a renderer and its context are torn down together.
    */
   template <typename Renderer, typename Context>
   inline void releaseRendererThenContext(std::unique_ptr<Renderer>& renderer, std::unique_ptr<Context>& context)
   {
      renderer.reset();
      context.reset();
   }

   /**
    * Identifies one GPU initialization attempt. Async WebGPU callbacks capture the value begin()
    * returned and bail out unless isCurrent() still holds, so they stay safe whatever order the
    * context and renderer are reset in (a raw pointer can be reused by the allocator).
    */
   class InitGeneration
   {
   public:
      /** Starts a new attempt; every earlier token becomes stale. */
      uint64_t begin() { return ++mCurrent; }
      /** Invalidates every outstanding token (shutdown, renderer switch). */
      void invalidate() { ++mCurrent; }
      bool isCurrent(uint64_t token) const { return token != 0 && token == mCurrent; }

   private:
      uint64_t mCurrent = 0;
   };
}
