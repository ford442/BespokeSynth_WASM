/**
 * BespokeSynth WASM - Band-limited oscillator shapes (header-only)
 *
 * The oscillator adapter's waveforms, owned by the WASM build so the desktop Source/Oscillator
 * stays as it is. Sine and triangle match the desktop shapes sample for sample. Saw and square
 * subtract a two-sample polynomial band-limited step (PolyBLEP) at each jump, which removes most
 * of the aliasing a naive saw or square folds back below Nyquist at high pitches; away from a
 * jump the samples are the naive ones.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace dsp
      {
         /** The oscillator adapter's `waveform` control, in its order. */
         enum class Waveform : int
         {
            Sine = 0,
            Saw = 1,
            Square = 2,
            Triangle = 3,
         };

         constexpr float kBlepPi = 3.14159265358979323846f;
         constexpr float kBlepTwoPi = 6.28318530717958647693f;

         inline Waveform waveformOf(int control)
         {
            return static_cast<Waveform>(((control % 4) + 4) % 4);
         }

         /**
          * Residual of a unit upward step at phase 0 for a phase `t` in cycles [0, 1) that advances
          * `dt` cycles a sample: non-zero only within one sample either side of the step.
          */
         inline float polyBlep(float t, float dt)
         {
            if (dt <= 0.0f)
               return 0.0f;
            if (t < dt)
            {
               t /= dt;
               return t + t - t * t - 1.0f;
            }
            if (t > 1.0f - dt)
            {
               t = (t - 1.0f) / dt;
               return t * t + t + t + 1.0f;
            }
            return 0.0f;
         }

         /**
          * One sample of `waveform` at `phase` radians in [0, 2 pi), with the phase advancing `dt`
          * cycles per sample (frequency / sample rate, at most 0.5).
          */
         inline float blepSample(Waveform waveform, float phase, float dt)
         {
            switch (waveform)
            {
               case Waveform::Saw:
               {
                  // Rises from -1 to 1 and drops by 2 at phase 0.
                  const float t = phase / kBlepTwoPi;
                  return t * 2.0f - 1.0f - polyBlep(t, dt);
               }
               case Waveform::Square:
               {
                  // +1 for the first half cycle: up by 2 at phase 0, down by 2 at half a cycle.
                  const float t = phase / kBlepTwoPi;
                  float half = t + 0.5f;
                  if (half >= 1.0f)
                     half -= 1.0f;
                  const float naive = phase > kBlepTwoPi * 0.5f ? -1.0f : 1.0f;
                  return naive + polyBlep(t, dt) - polyBlep(half, dt);
               }
               case Waveform::Triangle:
               {
                  // A quarter cycle ahead so it starts at zero (no click on start), as on the desktop.
                  const float shifted = std::fmod(phase + 0.5f * kBlepPi, kBlepTwoPi);
                  return std::fabs(shifted / kBlepTwoPi - 0.5f) * 4.0f - 1.0f;
               }
               case Waveform::Sine:
               default:
                  return std::sin(phase);
            }
         }

         /** Pulse-width limits: the wave never becomes a constant. */
         constexpr float kMinPulseWidth = 0.05f;
         constexpr float kMaxPulseWidth = 0.95f;

         /**
          * blepSample with the square's high part `width` of a cycle long. At 0.5, and for every other
          * waveform, exactly blepSample.
          */
         inline float blepSample(Waveform waveform, float phase, float dt, float width)
         {
            if (waveform != Waveform::Square || width == 0.5f)
               return blepSample(waveform, phase, dt);
            const float t = phase / kBlepTwoPi;
            float fall = t + 1.0f - width; // 0 where the wave drops
            if (fall >= 1.0f)
               fall -= 1.0f;
            return (t < width ? 1.0f : -1.0f) + polyBlep(t, dt) - polyBlep(fall, dt);
         }
      } // namespace dsp
   } // namespace wasm
} // namespace bespoke
