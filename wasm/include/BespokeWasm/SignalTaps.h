/**
 * BespokeSynth WASM - Read-only signal taps on watched module outputs
 *
 * The canvas shows what a cable carries, so the engine keeps a short, decimated history of
 * each output that has a cable on screen: min / max / power frames for Audio and Modulation
 * outputs, the newest value, and the last notes or pulses of an event output. The canvas
 * names the outputs it wants (AudioGraphEngine::setSignalWatches); with none named the
 * engine does no tap work at all. The engine never reads a tap back.
 *
 * A SignalTapBus is plain data with no pointers. The AudioWorklet engine's bus reaches the
 * UI module as bytes (engineProcessor.js through a SharedArrayBuffer), so both modules must
 * be built from this header; the main-thread players (ring, port, SDL) read the engine's
 * own bus. See docs/wasm/audio.md#signal-taps.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cmath>
#include <cstdint>
#include <type_traits>

namespace bespoke
{
   namespace wasm
   {
      /** Most outputs watched at once; cables from further outputs draw without a signal. */
      constexpr int kMaxSignalTaps = 64;
      /** Samples folded into one min / max frame. */
      constexpr int kSignalTapDecimation = 8;
      /** Frames kept per tap (about 21 ms at 48 kHz). A power of two. */
      constexpr int kSignalTapFrames = 128;
      /** Newest note-ons (or pulses) kept per event tap. A power of two. */
      constexpr int kSignalTapEvents = 8;

      static_assert((kSignalTapFrames & (kSignalTapFrames - 1)) == 0);
      static_assert((kSignalTapEvents & (kSignalTapEvents - 1)) == 0);

      enum class SignalTapKind : uint8_t
      {
         /** Nothing to show: the module is gone, does not run, or the port has no signal. */
         None,
         Audio,
         Modulation,
         Note,
         Pulse
      };

      /** One output the canvas wants to see: output `port` of module `moduleId`. */
      struct SignalWatch
      {
         int32_t moduleId = -1;
         int32_t port = 0;
      };

      struct SignalTap
      {
         int32_t moduleId = -1;
         int32_t port = 0;
         uint8_t kind = 0; // SignalTapKind
         uint8_t pad[3] = {};
         uint32_t frames = 0; // min / max frames completed since the slot was taken (wraps)
         uint32_t events = 0; // note-ons or pulses since the slot was taken (wraps)
         float value = 0.0f; // the newest sample
         /**
          * Where the module is in its cycle, 0..1 (WasmModuleAdapter::tapPhase: an LFO's phase, a
          * sequencer's step, an envelope's stage), negative when it has none.
          */
         float phase = -1.0f;
         // The frame being filled.
         float accLow = 0.0f;
         float accHigh = 0.0f;
         float accPower = 0.0f;
         uint32_t accCount = 0;
         /** Event `n` (counted by `events`) is at [n % kSignalTapEvents]; a pulse has pitch 0. */
         uint8_t eventPitch[kSignalTapEvents] = {};
         uint8_t eventVelocity[kSignalTapEvents] = {}; // 1..127
         /** Frame `n` (counted by `frames`) is at [n % kSignalTapFrames]. Stereo is read as its mid. */
         float low[kSignalTapFrames] = {};
         float high[kSignalTapFrames] = {};
         float power[kSignalTapFrames] = {}; // mean square
      };

      struct SignalTapBus
      {
         /** Slots in use: taps[0 .. count) are the watches, in the order they were named. */
         uint32_t count = 0;
         uint32_t pad[3] = {};
         SignalTap taps[kMaxSignalTaps] = {};
      };

      static_assert(std::is_trivially_copyable_v<SignalTapBus> && std::is_standard_layout_v<SignalTapBus>);

      constexpr int kSignalTapHeaderBytes = static_cast<int>(sizeof(SignalTapBus) - sizeof(SignalTap) * kMaxSignalTaps);

      /** Bytes of the bus that carry its `count` slots (what a copy to another thread needs). */
      inline int signalTapBusBytes(uint32_t count)
      {
         const uint32_t used = count > static_cast<uint32_t>(kMaxSignalTaps) ? static_cast<uint32_t>(kMaxSignalTaps) : count;
         return kSignalTapHeaderBytes + static_cast<int>(used * sizeof(SignalTap));
      }

      /** Hands the slot to a watch, with no history. */
      inline void resetSignalTap(SignalTap& tap, int moduleId, int port, SignalTapKind kind)
      {
         tap = SignalTap{};
         tap.moduleId = moduleId;
         tap.port = port;
         tap.kind = static_cast<uint8_t>(kind);
      }

      /** Forgets what the slot heard (transport stop), keeping whose it is. */
      inline void clearSignalTap(SignalTap& tap)
      {
         resetSignalTap(tap, tap.moduleId, tap.port, static_cast<SignalTapKind>(tap.kind));
      }

      /** `count` samples of the output (`right` null for mono or modulation). No allocation, no locks. */
      inline void writeSignalTap(SignalTap& tap, const float* left, const float* right, int count)
      {
         if (count <= 0)
            return;
         float low = tap.accLow;
         float high = tap.accHigh;
         float power = tap.accPower;
         uint32_t filled = tap.accCount;
         uint32_t frames = tap.frames;
         float value = tap.value;
         for (int i = 0; i < count; ++i)
         {
            value = right ? (left[i] + right[i]) * 0.5f : left[i];
            if (!std::isfinite(value))
               value = 0.0f;
            if (filled == 0)
            {
               low = value;
               high = value;
            }
            else
            {
               low = value < low ? value : low;
               high = value > high ? value : high;
            }
            power += value * value;
            if (++filled == static_cast<uint32_t>(kSignalTapDecimation))
            {
               const uint32_t at = frames % kSignalTapFrames;
               tap.low[at] = low;
               tap.high[at] = high;
               tap.power[at] = power / static_cast<float>(kSignalTapDecimation);
               ++frames;
               filled = 0;
               power = 0.0f;
            }
         }
         tap.accLow = low;
         tap.accHigh = high;
         tap.accPower = power;
         tap.accCount = filled;
         tap.frames = frames;
         tap.value = value;
      }

      inline void writeSignalTapEvent(SignalTap& tap, int pitch, float velocity)
      {
         int level = static_cast<int>(velocity * 127.0f + 0.5f);
         level = level < 1 ? 1 : (level > 127 ? 127 : level);
         const uint32_t at = tap.events % kSignalTapEvents;
         tap.eventPitch[at] = static_cast<uint8_t>(pitch < 0 ? 0 : (pitch > 127 ? 127 : pitch));
         tap.eventVelocity[at] = static_cast<uint8_t>(level);
         ++tap.events;
      }

      /** Frames of history a reader may use: at most the ring, less while the tap is new. */
      inline int signalTapAvailable(const SignalTap& tap)
      {
         return tap.frames < static_cast<uint32_t>(kSignalTapFrames) ? static_cast<int>(tap.frames) : kSignalTapFrames;
      }

      /** Frame `back` before the newest completed one (0 = newest), as a ring index. */
      inline int signalTapIndex(const SignalTap& tap, int back)
      {
         return static_cast<int>((tap.frames - 1u - static_cast<uint32_t>(back)) % kSignalTapFrames);
      }

      /** Peak |sample| and mean square over the newest `frames` frames (0 with no history). */
      inline void signalTapLevel(const SignalTap& tap, int frames, float& peak, float& meanSquare)
      {
         peak = 0.0f;
         meanSquare = 0.0f;
         const int available = signalTapAvailable(tap);
         if (frames > available)
            frames = available;
         if (frames <= 0)
            return;
         for (int back = 0; back < frames; ++back)
         {
            const int at = signalTapIndex(tap, back);
            const float low = -tap.low[at];
            const float high = tap.high[at];
            peak = low > peak ? low : peak;
            peak = high > peak ? high : peak;
            meanSquare += tap.power[at];
         }
         meanSquare /= static_cast<float>(frames);
      }
   } // namespace wasm
} // namespace bespoke
