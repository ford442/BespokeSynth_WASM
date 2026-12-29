#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace bespoke::wasm
{
   inline bool supportsWebGL2Version(int majorVersion)
   {
      return majorVersion >= 3;
   }

   /** What an untouched frame shows, and what the canvas clears to on both backends. */
   inline constexpr float kCanvasClearColor[4] = { 0.12f, 0.12f, 0.14f, 1.0f };

   /**
    * The canvas in both of its units. The host measures it (src/app/canvasSize.ts) and hands it over
    * in one bespoke_resize call; nothing on this side reads devicePixelRatio or a CSS size.
    *
    * width/height are layout pixels (CSS pixels, whole numbers). pixelWidth/pixelHeight are the
    * backing store. pixelRatio is backing pixels per layout pixel exactly as the host scaled, which
    * pixelWidth / width only approximates because both are rounded.
    */
   struct CanvasMetrics
   {
      int width = 800;
      int height = 600;
      int pixelWidth = 800;
      int pixelHeight = 600;
      float pixelRatio = 1.0f;
   };

   inline CanvasMetrics canvasMetrics(int width, int height, int pixelWidth, int pixelHeight, float pixelRatio)
   {
      CanvasMetrics metrics;
      metrics.width = std::max(1, width);
      metrics.height = std::max(1, height);
      metrics.pixelWidth = std::max(1, pixelWidth);
      metrics.pixelHeight = std::max(1, pixelHeight);
      metrics.pixelRatio = std::isfinite(pixelRatio) && pixelRatio > 0.0f ? pixelRatio : 1.0f;
      return metrics;
   }

   /** `pixels` within what the device can allocate; an unknown limit (0) does not limit. */
   inline int clampToTextureLimit(int pixels, int maxTextureDimension)
   {
      const int atLeastOne = std::max(1, pixels);
      return maxTextureDimension > 0 ? std::min(atLeastOne, maxTextureDimension) : atLeastOne;
   }

   /** What the canvas is presented as (?color=, src/colorMode.ts). WebGL2 is always Srgb. */
   enum class CanvasColorMode : uint8_t
   {
      Srgb = 0,
      DisplayP3 = 1,
      ExtendedP3 = 2, ///< display-p3 with values above 1.0 for HDR displays (rgba16float)
   };

   // What analyzer_fft.wgsl and the fs_live_* entry points need from a device.
   inline constexpr uint32_t kAnalyzerFragmentStorageBuffers = 2;
   inline constexpr uint32_t kAnalyzerWorkgroupSize = 256;

   inline bool analyzerFitsLimits(uint32_t fragmentStorageBuffers, uint32_t computeInvocations, uint32_t workgroupSizeX)
   {
      return fragmentStorageBuffers >= kAnalyzerFragmentStorageBuffers && computeInvocations >= kAnalyzerWorkgroupSize &&
             workgroupSizeX >= kAnalyzerWorkgroupSize;
   }

   // The vs_*_fetch entry points' quadRecords and cableRecords. A compatibility device may have none.
   inline constexpr uint32_t kVertexFetchStorageBuffers = 2;

   struct PixelRect
   {
      int x = 0;
      int y = 0;
      int width = 0;
      int height = 0;
      bool empty() const { return width <= 0 || height <= 0; }
   };

   /**
    * A clip rect in layout pixels as whole backing pixels, origin top-left, inside the target. Each
    * edge is rounded on its own, so rects that share an edge neither overlap nor leave a gap, and
    * both backends clip the same pixels (WebGPU also rejects a rect that leaves the attachment).
    */
   inline PixelRect scissorToPixels(const float (&rect)[4], float pixelRatio, int targetWidth, int targetHeight)
   {
      const auto edge = [pixelRatio](float value, int limit)
      {
         const float scaled = std::round(value * pixelRatio);
         if (!(scaled > 0.0f))
            return 0; // also NaN
         return scaled >= static_cast<float>(limit) ? limit : static_cast<int>(scaled);
      };
      PixelRect out;
      out.x = edge(rect[0], targetWidth);
      out.y = edge(rect[1], targetHeight);
      out.width = std::max(0, edge(rect[0] + rect[2], targetWidth) - out.x);
      out.height = std::max(0, edge(rect[1] + rect[3], targetHeight) - out.y);
      return out;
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
