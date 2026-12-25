/**
 * BespokeSynth WASM - Read-only taps on watched modules
 *
 * A module that shows what it is doing (WasmModuleAdapter::tapKind) has one tap: the
 * engine writes the module's newest output frames, the notes it holds, or bytes the
 * adapter chooses into a fixed slot as its step runs, and the panel draws from it.
 * The engine never reads a tap back.
 *
 * A TapBus is plain data with no pointers. The AudioWorklet engine's bus reaches the UI
 * module as bytes (engineProcessor.js through a SharedArrayBuffer), so both modules must
 * be built from this header. See docs/wasm/audio.md#module-taps.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cstdint>
#include <type_traits>

namespace bespoke
{
   namespace wasm
   {
      /** Most modules watched at once; further visualizers stay blank. */
      constexpr int kMaxTaps = 16;
      /** Newest frames kept per tap. A power of two, so the write position wraps with the counter. */
      constexpr int kTapFrames = 2048;

      /** Bytes of a tap beside its audio. At least one per MIDI pitch. */
      constexpr int kTapDataBytes = 256;

      static_assert((kTapFrames & (kTapFrames - 1)) == 0);

      enum class WasmTapKind : uint8_t
      {
         None,
         /** The module's main Audio output, stereo. */
         Audio,
         /** The notes its note output holds. */
         Notes,
         /** Whatever WasmModuleAdapter::writeTapData puts in ModuleTap::data. */
         Data
      };

      struct ModuleTap
      {
         int32_t moduleId = -1; // -1: free
         uint32_t frames = 0; // frames written since the slot was taken (wraps)
         /**
          * Notes taps: data[pitch] is the velocity (1..127) of a held pitch, 0 when it is not
          * held. Data taps: laid out by the adapter.
          */
         uint8_t data[kTapDataBytes] = {};
         float left[kTapFrames] = {};
         float right[kTapFrames] = {};
      };

      struct TapBus
      {
         ModuleTap taps[kMaxTaps] = {};
      };

      static_assert(std::is_trivially_copyable_v<TapBus> && std::is_standard_layout_v<TapBus>);

      inline const ModuleTap* findTap(const TapBus& bus, int moduleId)
      {
         if (moduleId < 0)
            return nullptr;
         for (const ModuleTap& tap : bus.taps)
         {
            if (tap.moduleId == moduleId)
               return &tap;
         }
         return nullptr;
      }

      /** Hands the slot to `moduleId` (-1 frees it) with silence and no held notes. */
      inline void resetTap(ModuleTap& tap, int moduleId)
      {
         tap = ModuleTap{};
         tap.moduleId = moduleId;
      }

      inline void writeTap(ModuleTap& tap, const float* left, const float* right, int count)
      {
         for (int i = 0; i < count; ++i)
         {
            const uint32_t at = (tap.frames + static_cast<uint32_t>(i)) % kTapFrames;
            tap.left[at] = left[i];
            tap.right[at] = right[i];
         }
         tap.frames += static_cast<uint32_t>(count);
      }

      inline void writeTapNote(ModuleTap& tap, int pitch, float velocity, bool noteOn)
      {
         if (pitch < 0 || pitch >= 128)
            return;
         int value = 0;
         if (noteOn && velocity > 0.0f)
         {
            value = static_cast<int>(velocity * 127.0f + 0.5f);
            value = value < 1 ? 1 : (value > 127 ? 127 : value);
         }
         tap.data[pitch] = static_cast<uint8_t>(value);
      }

      /** The newest `count` (at most kTapFrames) frames of one channel, oldest first. */
      inline void copyTap(const ModuleTap& tap, int channel, float* out, int count)
      {
         if (count > kTapFrames)
            count = kTapFrames;
         const float* source = channel == 0 ? tap.left : tap.right;
         const uint32_t start = tap.frames - static_cast<uint32_t>(count);
         for (int i = 0; i < count; ++i)
            out[i] = source[(start + static_cast<uint32_t>(i)) % kTapFrames];
      }
   } // namespace wasm
} // namespace bespoke
