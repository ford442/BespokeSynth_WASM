/**
 * BespokeSynth WASM - WebGPU pass timer (timestamp queries, ?gpuProfile=1). See GpuPassTimer.h.
 *
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/GpuPassTimer.h"

#include <cstdio>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         enum class SlotState : uint8_t
         {
            Free,
            Encoded, // resolve and copy recorded, command buffer not yet submitted
            Mapping, // mapAsync in flight
         };
      } // namespace

      /**
       * Outlives the timer while a map callback is pending: the callback holds a reference, and a
       * buffer released by release() is never touched again (`alive` is false).
       */
      struct GpuPassTimer::Shared
      {
         struct Slot
         {
            WGPUBuffer buffer = nullptr;
            SlotState state = SlotState::Free;
            uint32_t mask = 0;
         };
         std::array<Slot, kReadbackSlots> slots{};
         GpuPassTimingStats stats;
         bool alive = true;
      };

      namespace
      {
         struct MapTicket
         {
            std::shared_ptr<void> keepAlive;
            void* shared;
            size_t slot;
         };
      } // namespace

      bool GpuPassTimer::create(WGPUDevice device)
      {
         release();
         if (!device)
            return false;

         WGPUQuerySetDescriptor queryDesc = {};
         queryDesc.label = WGPUStringView{ "gpu pass timestamps", WGPU_STRLEN };
         queryDesc.type = WGPUQueryType_Timestamp;
         queryDesc.count = kGpuTimestampCount;
         mQuerySet = wgpuDeviceCreateQuerySet(device, &queryDesc);
         if (!mQuerySet)
            return false;

         WGPUBufferDescriptor resolveDesc = {};
         resolveDesc.label = WGPUStringView{ "gpu pass timestamp resolve", WGPU_STRLEN };
         resolveDesc.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
         resolveDesc.size = kResolveBytes;
         mResolveBuffer = wgpuDeviceCreateBuffer(device, &resolveDesc);

         mShared = std::make_shared<Shared>();
         bool ok = mResolveBuffer != nullptr;
         for (auto& slot : mShared->slots)
         {
            WGPUBufferDescriptor readDesc = {};
            readDesc.label = WGPUStringView{ "gpu pass timestamp readback", WGPU_STRLEN };
            readDesc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
            readDesc.size = kResolveBytes;
            slot.buffer = wgpuDeviceCreateBuffer(device, &readDesc);
            ok = ok && slot.buffer != nullptr;
         }
         if (!ok)
         {
            release();
            return false;
         }

         for (size_t i = 0; i < kGpuPassCount; ++i)
         {
            mWrites[i] = WGPU_PASS_TIMESTAMP_WRITES_INIT;
            mWrites[i].querySet = mQuerySet;
            mWrites[i].beginningOfPassWriteIndex = static_cast<uint32_t>(2 * i);
            mWrites[i].endOfPassWriteIndex = static_cast<uint32_t>(2 * i + 1);
         }
         printf("GpuPassTimer: timestamp queries on (%u passes)\n", static_cast<unsigned>(kGpuPassCount));
         return true;
      }

      void GpuPassTimer::release()
      {
         if (mShared)
         {
            // A buffer with a pending map is destroyed by its release; its callback then sees
            // alive == false and leaves it alone.
            mShared->alive = false;
            for (auto& slot : mShared->slots)
            {
               if (slot.buffer)
                  wgpuBufferRelease(slot.buffer);
               slot.buffer = nullptr;
            }
            mShared.reset();
         }
         if (mResolveBuffer)
            wgpuBufferRelease(mResolveBuffer);
         mResolveBuffer = nullptr;
         if (mQuerySet)
            wgpuQuerySetRelease(mQuerySet);
         mQuerySet = nullptr;
         mFrameMask = 0;
         mEncodedSlot = -1;
      }

      const WGPUPassTimestampWrites* GpuPassTimer::writesFor(GpuPass pass)
      {
         const size_t index = static_cast<size_t>(pass);
         if (!mQuerySet || index >= kGpuPassCount)
            return nullptr;
         mFrameMask |= 1u << index;
         return &mWrites[index];
      }

      void GpuPassTimer::encodeResolve(WGPUCommandEncoder encoder)
      {
         mEncodedSlot = -1;
         if (!mQuerySet || !encoder || mFrameMask == 0)
            return;
         for (size_t i = 0; i < kReadbackSlots; ++i)
         {
            auto& slot = mShared->slots[i];
            if (slot.state != SlotState::Free)
               continue;
            wgpuCommandEncoderResolveQuerySet(encoder, mQuerySet, 0, kGpuTimestampCount, mResolveBuffer, 0);
            wgpuCommandEncoderCopyBufferToBuffer(encoder, mResolveBuffer, 0, slot.buffer, 0, kResolveBytes);
            slot.state = SlotState::Encoded;
            slot.mask = mFrameMask;
            mEncodedSlot = static_cast<int>(i);
            return;
         }
         // Every readback is still in flight: this frame goes untimed.
      }

      void GpuPassTimer::afterSubmit()
      {
         if (mEncodedSlot < 0 || !mShared)
            return;
         auto& slot = mShared->slots[static_cast<size_t>(mEncodedSlot)];
         slot.state = SlotState::Mapping;

         // Spontaneous: nothing pumps wgpuInstanceProcessEvents once the app runs.
         WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
         info.mode = WGPUCallbackMode_AllowSpontaneous;
         info.callback = &GpuPassTimer::onMapped;
         info.userdata1 = new MapTicket{ mShared, mShared.get(), static_cast<size_t>(mEncodedSlot) };
         mEncodedSlot = -1;
         wgpuBufferMapAsync(slot.buffer, WGPUMapMode_Read, 0, kResolveBytes, info);
      }

      void GpuPassTimer::onMapped(WGPUMapAsyncStatus status, WGPUStringView /*message*/, void* userdata1, void* /*userdata2*/)
      {
         auto* ticket = static_cast<MapTicket*>(userdata1);
         auto* shared = static_cast<Shared*>(ticket->shared);
         if (shared->alive)
         {
            auto& slot = shared->slots[ticket->slot];
            if (status == WGPUMapAsyncStatus_Success)
            {
               uint64_t timestamps[kGpuTimestampCount] = {};
               if (const void* data = wgpuBufferGetConstMappedRange(slot.buffer, 0, kResolveBytes))
               {
                  std::memcpy(timestamps, data, sizeof(timestamps));
                  shared->stats.recordResolved(timestamps, slot.mask);
               }
               wgpuBufferUnmap(slot.buffer);
            }
            slot.state = SlotState::Free;
         }
         delete ticket;
      }

      const GpuPassTimingStats& GpuPassTimer::stats() const
      {
         static const GpuPassTimingStats kEmpty;
         return mShared ? mShared->stats : kEmpty;
      }
   } // namespace wasm
} // namespace bespoke
