#include "BespokeWasm/GpuContextUtils.h"
#include "BespokeWasm/GpuErrorCounter.h"

#include <cassert>
#include <limits>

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
   assert(physicalPixels(800, 2.0) == 1600);
   assert(physicalPixels(0, 2.0) == 1);
   assert(physicalPixels(100, std::numeric_limits<double>::infinity()) == 100);
   assert(physicalPixels(max, 2.0) == max);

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
}
