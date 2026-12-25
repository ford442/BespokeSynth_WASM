#include "BespokeWasm/GpuContextUtils.h"
#include "BespokeWasm/GpuErrorCounter.h"
#include "BespokeWasm/InitPhase.h"
#include "BespokeWasm/GpuPassTiming.h"

#include <cassert>
#include <limits>
#include <memory>
#include <vector>

int main()
{
   using bespoke::wasm::supportsWebGL2Version;
   assert(!supportsWebGL2Version(0));
   assert(!supportsWebGL2Version(2));
   assert(supportsWebGL2Version(3));
   assert(supportsWebGL2Version(4));

   // The host's measurements are kept as they are; only nonsense is replaced.
   {
      using bespoke::wasm::canvasMetrics;
      const auto exact = canvasMetrics(1024, 700, 1281, 876, 1.25f);
      assert(exact.width == 1024 && exact.height == 700);
      assert(exact.pixelWidth == 1281 && exact.pixelHeight == 876 && exact.pixelRatio == 1.25f);
      const auto invalid = canvasMetrics(0, -5, 0, -1, std::numeric_limits<float>::quiet_NaN());
      assert(invalid.width == 1 && invalid.height == 1 && invalid.pixelWidth == 1 && invalid.pixelHeight == 1);
      assert(invalid.pixelRatio == 1.0f);
      assert(canvasMetrics(10, 10, 10, 10, 0.0f).pixelRatio == 1.0f);
      assert(canvasMetrics(10, 10, 10, 10, std::numeric_limits<float>::infinity()).pixelRatio == 1.0f);
   }

   {
      using bespoke::wasm::clampToTextureLimit;
      assert(clampToTextureLimit(9000, 8192) == 8192);
      assert(clampToTextureLimit(1280, 8192) == 1280);
      assert(clampToTextureLimit(9000, 0) == 9000);
      assert(clampToTextureLimit(0, 8192) == 1);
   }

   // The analyzer needs its full workgroup and both storage buffers in the fragment stage.
   assert(bespoke::wasm::analyzerFitsLimits(8, 256, 256));
   assert(!bespoke::wasm::analyzerFitsLimits(0, 256, 256));
   assert(!bespoke::wasm::analyzerFitsLimits(4, 128, 256));
   assert(!bespoke::wasm::analyzerFitsLimits(4, 256, 128));

   // Clip rects land on whole backing pixels inside the target, whatever the scale.
   {
      using bespoke::wasm::scissorToPixels;
      const float left[4] = { 10.0f, 20.0f, 33.0f, 40.0f };
      const float right[4] = { 43.0f, 20.0f, 30.0f, 40.0f };
      for (const float ratio : { 1.0f, 1.1f, 1.25f, 1.5f, 1.75f, 2.0f })
      {
         const auto a = scissorToPixels(left, ratio, 1000, 1000);
         const auto b = scissorToPixels(right, ratio, 1000, 1000);
         assert(a.x + a.width == b.x); // a shared edge stays shared
         assert(a.y == b.y && a.height == b.height && !a.empty());
      }
      const float outside[4] = { -10.0f, -10.0f, 5000.0f, 5000.0f };
      const auto whole = scissorToPixels(outside, 1.5f, 640, 480);
      assert(whole.x == 0 && whole.y == 0 && whole.width == 640 && whole.height == 480);
      const float beyond[4] = { 700.0f, 10.0f, 20.0f, 20.0f };
      assert(scissorToPixels(beyond, 1.0f, 640, 480).empty());
      const float negative[4] = { 10.0f, 10.0f, -5.0f, 20.0f };
      assert(scissorToPixels(negative, 1.0f, 640, 480).empty());
   }

   {
      using bespoke::wasm::InitPhase;
      using bespoke::wasm::legacyInitState;
      using bespoke::wasm::RendererBackendType;
      for (const auto backend : { RendererBackendType::WebGPU, RendererBackendType::WebGL2 })
      {
         const bool gl = backend == RendererBackendType::WebGL2;
         assert(legacyInitState(InitPhase::NotStarted, backend) == 0);
         assert(legacyInitState(InitPhase::ContextRequested, backend) == (gl ? 6 : 1));
         assert(legacyInitState(InitPhase::ContextReady, backend) == (gl ? 7 : 2));
         assert(legacyInitState(InitPhase::RendererReady, backend) == 3);
         assert(legacyInitState(InitPhase::AudioReady, backend) == 4);
         assert(legacyInitState(InitPhase::FullyInitialized, backend) == 5);
         assert(legacyInitState(InitPhase::Failed, backend) == -1);
      }
   }

   uintptr_t staleToken;
   {
      GpuErrorCounter first;
      staleToken = first.token();
      GpuErrorCounter::record(staleToken);
      GpuErrorCounter::record(staleToken);
      assert(first.count() == 2);
   }
   GpuErrorCounter second;
   assert(second.token() != staleToken);
   GpuErrorCounter::record(staleToken);
   assert(second.count() == 0);
   GpuErrorCounter::record(second.token());
   assert(second.count() == 1);

   // A failed capability query (or an empty list) keeps the fallback instead of reading formats[0].
   {
      using bespoke::wasm::chooseSurfaceFormat;
      const int formats[] = { 7, 9 };
      assert(chooseSurfaceFormat(true, formats, 2, 1) == 7);
      assert(chooseSurfaceFormat(false, formats, 2, 1) == 1);
      assert(chooseSurfaceFormat(true, formats, 0, 1) == 1);
      assert(chooseSurfaceFormat<int>(true, nullptr, 3, 1) == 1);
   }

   // The renderer is destroyed before the context it points at.
   {
      std::vector<int> order;
      struct Context
      {
         std::vector<int>* order;
         ~Context() { order->push_back(2); }
      };
      struct Renderer
      {
         std::vector<int>* order;
         ~Renderer() { order->push_back(1); }
      };
      auto context = std::make_unique<Context>(Context{ &order });
      auto renderer = std::make_unique<Renderer>(Renderer{ &order });
      order.clear(); // the temporaries above also ran their destructors
      bespoke::wasm::releaseRendererThenContext(renderer, context);
      assert((order == std::vector<int>{ 1, 2 }));
   }

   // A callback's token goes stale on the next attempt or on invalidate, wherever the pointers point.
   {
      bespoke::wasm::InitGeneration generation;
      assert(!generation.isCurrent(0));
      const uint64_t first = generation.begin();
      assert(generation.isCurrent(first));
      const uint64_t second = generation.begin();
      assert(!generation.isCurrent(first) && generation.isCurrent(second));
      generation.invalidate();
      assert(!generation.isCurrent(second));
   }

   // Pass timings from resolved timestamps (ns): unwritten (zero) or reversed pairs are ignored,
   // and only the passes a frame wrote are recorded.
   {
      using bespoke::wasm::GpuPass;
      using bespoke::wasm::gpuPassStatField;
      using bespoke::wasm::GpuPassTimingStats;
      GpuPassTimingStats stats;
      assert(gpuPassStatField(stats, 0, 3) == 0.0);
      assert(!stats.record(GpuPass::Main2D, 0, 5'000'000));
      assert(!stats.record(GpuPass::Main2D, 9'000'000, 5'000'000));
      assert(stats.get(GpuPass::Main2D).samples == 0);

      assert(stats.record(GpuPass::Main2D, 1'000'000, 3'000'000));
      assert(stats.get(GpuPass::Main2D).lastMs == 2.0);
      assert(stats.get(GpuPass::Main2D).avgMs == 2.0); // the first sample sets the average
      assert(stats.record(GpuPass::Main2D, 10'000'000, 28'000'000));
      assert(stats.get(GpuPass::Main2D).lastMs == 18.0);
      assert(stats.get(GpuPass::Main2D).avgMs == 2.0 + 16.0 / 16.0);
      assert(stats.get(GpuPass::Main2D).maxMs == 18.0);
      assert(gpuPassStatField(stats, 0, 3) == 2.0);

      const uint64_t resolved[bespoke::wasm::kGpuTimestampCount] = { 100, 600'100, 1'000'000, 1'500'000 };
      GpuPassTimingStats frame;
      frame.recordResolved(resolved, 1u << static_cast<int>(GpuPass::AnalyzerFft));
      assert(frame.get(GpuPass::Main2D).samples == 0);
      assert(frame.get(GpuPass::AnalyzerFft).lastMs == 0.5);
      frame.recordResolved(resolved, 0b11);
      assert(frame.get(GpuPass::Main2D).lastMs == 0.6);
      assert(gpuPassStatField(frame, 1, 3) == 2.0);
      assert(gpuPassStatField(frame, 2, 0) == -1.0);
      assert(gpuPassStatField(frame, 0, 7) == -1.0);
      frame.reset();
      assert(frame.get(GpuPass::AnalyzerFft).samples == 0);
   }
}
