#pragma once

/**
 * GPU pass timings from WebGPU timestamp queries (?gpuProfile=1).
 *
 * Header-only and free of WebGPU types so it builds in the native tests; GpuPassTimer
 * (WebGPUContext.cpp) owns the query set and feeds resolved timestamps in here.
 */

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {
      /** Timed passes. The values index the C API (bespoke_get_gpu_pass_timing) and the TS reader. */
      enum class GpuPass : uint8_t
      {
         Main2D = 0, // the frame's render pass (every 2D draw)
         AnalyzerFft = 1, // the analyzer's FFT compute pass (only on frames that show a live analyzer)
         Count
      };

      inline constexpr size_t kGpuPassCount = static_cast<size_t>(GpuPass::Count);
      /** Each pass writes a timestamp at its beginning (2 * pass) and end (2 * pass + 1). */
      inline constexpr uint32_t kGpuTimestampCount = static_cast<uint32_t>(kGpuPassCount * 2);

      /** What the profiler is doing: off, asked for but the adapter has no timestamp-query, or on. */
      enum class GpuProfilingState : int
      {
         Off = 0,
         Unsupported = 1,
         Active = 2,
      };

      struct GpuPassStats
      {
         double lastMs = 0.0;
         /** Exponential moving average over roughly the last 16 samples. */
         double avgMs = 0.0;
         /** Largest sample since the last reset. */
         double maxMs = 0.0;
         uint64_t samples = 0;
      };

      class GpuPassTimingStats
      {
      public:
         static constexpr double kSmoothing = 1.0 / 16.0;

         /**
          * Records one pass from its resolved timestamps (nanoseconds). Returns false and keeps the
          * stats unchanged when the pair is not a measurement: either value zero (the query was not
          * written) or an end before the beginning (implementations may reorder across passes).
          */
         bool record(GpuPass pass, uint64_t beginNs, uint64_t endNs)
         {
            const size_t index = static_cast<size_t>(pass);
            if (index >= kGpuPassCount || beginNs == 0 || endNs == 0 || endNs < beginNs)
               return false;
            const double ms = static_cast<double>(endNs - beginNs) / 1.0e6;
            GpuPassStats& stats = mStats[index];
            stats.lastMs = ms;
            stats.avgMs = stats.samples == 0 ? ms : stats.avgMs + (ms - stats.avgMs) * kSmoothing;
            stats.maxMs = std::max(stats.maxMs, ms);
            ++stats.samples;
            return true;
         }

         /** Records every pass whose bit is set in `writtenMask`, from a resolved query set. */
         void recordResolved(const uint64_t (&timestamps)[kGpuTimestampCount], uint32_t writtenMask)
         {
            for (size_t i = 0; i < kGpuPassCount; ++i)
            {
               if (writtenMask & (1u << i))
                  record(static_cast<GpuPass>(i), timestamps[2 * i], timestamps[2 * i + 1]);
            }
         }

         const GpuPassStats& get(GpuPass pass) const { return mStats[std::min(static_cast<size_t>(pass), kGpuPassCount - 1)]; }

         void reset() { mStats = {}; }

      private:
         std::array<GpuPassStats, kGpuPassCount> mStats{};
      };

      /**
       * One field of a pass's stats for the C API: 0 last, 1 average, 2 max (ms), 3 sample count.
       * -1 for an unknown pass or field.
       */
      inline double gpuPassStatField(const GpuPassTimingStats& stats, int pass, int field)
      {
         if (pass < 0 || pass >= static_cast<int>(kGpuPassCount))
            return -1.0;
         const GpuPassStats& s = stats.get(static_cast<GpuPass>(pass));
         switch (field)
         {
            case 0:
               return s.lastMs;
            case 1:
               return s.avgMs;
            case 2:
               return s.maxMs;
            case 3:
               return static_cast<double>(s.samples);
            default:
               return -1.0;
         }
      }
   } // namespace wasm
} // namespace bespoke
