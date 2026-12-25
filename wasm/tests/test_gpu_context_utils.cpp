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
   using bespoke::wasm::cssPixels;
   using bespoke::wasm::physicalPixels;
   using bespoke::wasm::supportsWebGL2Version;
   const int max = std::numeric_limits<int>::max();
   assert(!supportsWebGL2Version(0));
   assert(!supportsWebGL2Version(2));
   assert(supportsWebGL2Version(3));
   assert(supportsWebGL2Version(4));
   assert(cssPixels(800.8) == 800);
   assert(cssPixels(0.1) == 1);
   assert(cssPixels(0.0) == 0);
   assert(cssPixels(std::numeric_limits<double>::quiet_NaN()) == 0);
   assert(cssPixels(std::numeric_limits<double>::infinity()) == 0);
   assert(cssPixels(1e100) == max);
   const auto size = bespoke::wasm::canvasCssSize(true, 800.8, 600.9, 20, 30);
   assert(size.width == 800 && size.height == 600 && !size.usedFallback);
   const auto invalid = bespoke::wasm::canvasCssSize(true, 800, 0, 20, 30);
   assert(invalid.width == 20 && invalid.height == 30 && invalid.usedFallback);
   const auto failed = bespoke::wasm::canvasCssSize(false, 800, 600, 0, 0);
   assert(failed.width == 0 && failed.height == 0 && failed.usedFallback);
   assert(physicalPixels(800, 2.0) == 1600);
   assert(physicalPixels(0, 2.0) == 1);
   assert(physicalPixels(100, std::numeric_limits<double>::infinity()) == 100);
   assert(physicalPixels(max, 2.0) == max);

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
