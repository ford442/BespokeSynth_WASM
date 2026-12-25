/**
 * BespokeSynth WASM - Reading a sample buffer at any speed (header-only, allocation-free)
 *
 * At or below the recorded pitch: 4-point cubic (Catmull-Rom), which plays the file itself, bit for
 * bit, at speed 1. Above it: a Lanczos lowpass (3 lobes) stretched by the speed, so partials the
 * faster playback would push past Nyquist are filtered out instead of folding back.
 *
 * A loop is read as a circle: the kernel's neighbours past the loop end come from the loop start,
 * and with a crossfade the end of the loop blends into what comes before its start.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace dsp
      {

         /** The part of a sample that repeats, in whole frames. */
         struct SampleLoop
         {
            bool on = false;
            int end = 0;
            /** Frames the position goes back at `end`; the loop's period. */
            int period = 1;
            /** Length of the blend that ends at `end`. */
            int fade = 0;

            int start() const { return end - period; }

            /**
             * Loops [loopStart, loopEnd) with `crossfade` frames, clamped to the loop's length. The
             * blend uses the material before loopStart, which keeps the period. Without enough of it
             * (a loop of the whole file) the loop's own head is blended in, at most half the loop, and
             * the period is that much shorter.
             */
            static SampleLoop make(int loopStart, int loopEnd, int crossfade)
            {
               SampleLoop loop;
               loop.on = true;
               loop.end = std::max(1, loopEnd);
               loopStart = std::clamp(loopStart, 0, loop.end - 1);
               const int length = loop.end - loopStart;
               loop.fade = std::clamp(crossfade, 0, length);
               loop.period = length;
               if (loop.fade > loopStart)
               {
                  loop.fade = std::min(loop.fade, length / 2);
                  loop.period = length - loop.fade;
               }
               return loop;
            }
         };

         namespace samplereader
         {
            constexpr int kLobes = 3;
            constexpr int kStepsPerLobe = 256;

            /** One side of the Lanczos kernel, 0..kLobes. */
            struct LanczosTable
            {
               float value[kLobes * kStepsPerLobe + 2]{};

               LanczosTable()
               {
                  constexpr double kPi = 3.14159265358979323846;
                  value[0] = 1.0f;
                  for (int i = 1; i < kLobes * kStepsPerLobe; ++i)
                  {
                     const double x = kPi * i / kStepsPerLobe;
                     value[i] = static_cast<float>(std::sin(x) / x * std::sin(x / kLobes) / (x / kLobes));
                  }
               }

               float at(float x) const
               {
                  const float place = std::fabs(x) * static_cast<float>(kStepsPerLobe);
                  const int index = static_cast<int>(place);
                  if (index >= kLobes * kStepsPerLobe)
                     return 0.0f;
                  return value[index] + (value[index + 1] - value[index]) * (place - static_cast<float>(index));
               }
            };

            /** Built when the module starts, not on the audio thread's first note. */
            inline const LanczosTable kLanczos;
         }

         class SampleReader
         {
         public:
            /** Speeds above this alias a little: the kernel grows with the speed and has to end somewhere. */
            static constexpr float kMaxStretch = 16.0f;

            SampleReader(const float* left, const float* right, int frames, const SampleLoop& loop)
            : mData{ left, right }
            , mFrames(frames)
            , mLoop(loop)
            {
            }

            /** The sample at `position`, read at `speed` frames per output frame. `looped`: past the first wrap. */
            void read(double position, float speed, bool looped, float& left, float& right) const
            {
               const int index = static_cast<int>(std::floor(position));
               const auto frac = static_cast<float>(position - index);
               if (speed <= 1.0f)
               {
                  if (frac == 0.0f)
                  {
                     const float weight = 1.0f;
                     convolve(&weight, index, 1, looped, left, right);
                     return;
                  }
                  const float f2 = frac * frac;
                  const float f3 = f2 * frac;
                  const float weights[4] = { 0.5f * (-f3 + 2.0f * f2 - frac), 0.5f * (3.0f * f3 - 5.0f * f2 + 2.0f),
                                             0.5f * (-3.0f * f3 + 4.0f * f2 + frac), 0.5f * (f3 - f2) };
                  convolve(weights, index - 1, 4, looped, left, right);
                  return;
               }
               constexpr int kMaxTaps = 2 * samplereader::kLobes * static_cast<int>(kMaxStretch) + 2;
               const float stretch = std::min(speed, kMaxStretch);
               const float reach = static_cast<float>(samplereader::kLobes) * stretch;
               const int first = static_cast<int>(std::ceil(frac - reach)); // relative to index
               const int count = std::min(kMaxTaps, static_cast<int>(std::floor(frac + reach)) - first + 1);
               float weights[kMaxTaps];
               float sum = 0.0f;
               for (int i = 0; i < count; ++i)
               {
                  weights[i] = samplereader::kLanczos.at((static_cast<float>(first + i) - frac) / stretch);
                  sum += weights[i];
               }
               const float scale = 1.0f / sum;
               for (int i = 0; i < count; ++i)
                  weights[i] *= scale;
               convolve(weights, index + first, count, looped, left, right);
            }

         private:
            void convolve(const float* weights, int first, int count, bool looped, float& left, float& right) const
            {
               const bool stereo = mData[1] != mData[0];
               const int last = first + count - 1;
               float sum[2] = { 0.0f, 0.0f };
               const bool plain = first >= 0 && last < mFrames &&
                                  (!mLoop.on || (last < mLoop.end - mLoop.fade && (!looped || first >= mLoop.start())));
               for (int ch = 0; ch < (stereo ? 2 : 1); ++ch)
               {
                  if (plain)
                  {
                     const float* data = mData[ch] + first;
                     for (int i = 0; i < count; ++i)
                        sum[ch] += weights[i] * data[i];
                  }
                  else
                  {
                     for (int i = 0; i < count; ++i)
                        sum[ch] += weights[i] * frameAt(mData[ch], first + i, looped);
                  }
               }
               left = sum[0];
               right = stereo ? sum[1] : sum[0];
            }

            float frameAt(const float* data, int frame, bool looped) const
            {
               if (mLoop.on)
               {
                  if (frame >= mLoop.end)
                     frame = mLoop.start() + (frame - mLoop.end) % mLoop.period;
                  else if (looped && frame < mLoop.start())
                     frame = mLoop.end - 1 - (mLoop.start() - 1 - frame) % mLoop.period;
                  const int into = frame - (mLoop.end - mLoop.fade);
                  if (into > 0)
                  {
                     const float t = static_cast<float>(into) / static_cast<float>(mLoop.fade);
                     return rawFrame(data, frame) * (1.0f - t) + rawFrame(data, frame - mLoop.period) * t;
                  }
               }
               return rawFrame(data, frame);
            }

            /** Silence before the first frame and after the last. */
            float rawFrame(const float* data, int frame) const { return frame >= 0 && frame < mFrames ? data[frame] : 0.0f; }

            const float* mData[2];
            int mFrames;
            SampleLoop mLoop;
         };

      } // namespace dsp
   } // namespace wasm
} // namespace bespoke
