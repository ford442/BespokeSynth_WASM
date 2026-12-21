#pragma once

/**
 * WebGPU timestamp queries around the frame's passes (?gpuProfile=1).
 *
 * The device only has the timestamp-query feature when profiling was asked for and the adapter
 * offers it (WebGPUContext), so nothing here runs in a normal session. Each frame:
 *   beginFrame()             forget which passes wrote timestamps
 *   writesFor(pass)          timestampWrites for that pass's descriptor (marks it written)
 *   encodeResolve(encoder)   resolve the query set into a free readback buffer, on the frame's
 *                            last command encoder (after every timed pass was encoded)
 *   afterSubmit()            map that buffer; its callback records the durations
 * Readbacks are asynchronous and a few frames behind; a frame with no free buffer is not timed.
 */

#include "BespokeWasm/GpuPassTiming.h"

#include <webgpu/webgpu.h>

#include <array>
#include <memory>

namespace bespoke
{
   namespace wasm
   {
      class GpuPassTimer
      {
      public:
         GpuPassTimer() = default;
         ~GpuPassTimer() { release(); }
         GpuPassTimer(const GpuPassTimer&) = delete;
         GpuPassTimer& operator=(const GpuPassTimer&) = delete;

         /** Creates the query set and buffers. The device must have WGPUFeatureName_TimestampQuery. */
         bool create(WGPUDevice device);
         /** Releases everything; readbacks still in flight are dropped. */
         void release();
         bool active() const { return mQuerySet != nullptr; }

         void beginFrame() { mFrameMask = 0; }
         /** nullptr when profiling is off; otherwise writes for `pass`, valid until the next call. */
         const WGPUPassTimestampWrites* writesFor(GpuPass pass);
         void encodeResolve(WGPUCommandEncoder encoder);
         void afterSubmit();

         const GpuPassTimingStats& stats() const;

      private:
         static constexpr size_t kReadbackSlots = 3;
         static constexpr uint64_t kResolveBytes = kGpuTimestampCount * sizeof(uint64_t);

         struct Shared;
         static void onMapped(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1, void* userdata2);

         WGPUQuerySet mQuerySet = nullptr;
         WGPUBuffer mResolveBuffer = nullptr;
         std::shared_ptr<Shared> mShared;
         std::array<WGPUPassTimestampWrites, kGpuPassCount> mWrites{};
         uint32_t mFrameMask = 0;
         int mEncodedSlot = -1;
      };
   } // namespace wasm
} // namespace bespoke
