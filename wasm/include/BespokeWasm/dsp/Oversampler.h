/**
 * BespokeSynth WASM - 2x / 4x oversampling for nonlinear DSP
 *
 * Linear-phase halfband FIR stages (Kaiser-windowed sinc): a nonlinearity run at 2x or 4x the host
 * rate aliases far less, because the harmonics it makes above the host's Nyquist are filtered out
 * before decimation instead of folding back into the audio band. Each stage keeps its own history,
 * so one Oversampler serves one channel. Latency is a whole number of host samples (latency(),
 * sourceLatency()), which the adapter reports so the plan can line up parallel paths.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <array>

namespace bespoke
{
   namespace wasm
   {
      namespace dsp
      {
         /**
          * Non-zero side taps h[c - (2j + 1)] of a halfband filter with centre tap 0.5 (the taps at
          * even distances from the centre are zero). Base rate <-> 2x: 63 taps, about -80 dB from
          * 0.29 fs (aliases land above 20 kHz at 48 kHz), ripple under 0.001 dB to 20 kHz.
          */
         inline constexpr std::array<float, 16> kHalfband2xTaps = {
            3.170728513e-01f,
            -1.024425021e-01f,
            5.772404061e-02f,
            -3.748937911e-02f,
            2.563768360e-02f,
            -1.780469905e-02f,
            1.231558223e-02f,
            -8.376209881e-03f,
            5.543646654e-03f,
            -3.534414071e-03f,
            2.145908431e-03f,
            -1.222075923e-03f,
            6.381063336e-04f,
            -2.935600618e-04f,
            1.090362234e-04f,
            -2.401525086e-05f,
         };
         /** 2x <-> 4x: the band above the host's 20 kHz is already empty, so 19 taps reach -81 dB. */
         inline constexpr std::array<float, 5> kHalfband4xTaps = {
            3.034402154e-01f,
            -6.824660425e-02f,
            1.744760458e-02f,
            -2.706674042e-03f,
            6.545833864e-05f,
         };

         /**
          * One 2x halfband stage with S side taps per side (4S - 1 taps). up() turns a sample into
          * two at twice the rate; down() turns two into one. Up then down delays by 2S - 1 samples
          * of the lower rate.
          */
         template <int S>
         class HalfbandStage
         {
         public:
            static constexpr int kSideTaps = S;
            static constexpr int kRoundTripLatency = 2 * S - 1;

            explicit HalfbandStage(const std::array<float, S>& taps)
            : mTaps(taps.data())
            {
            }

            void reset()
            {
               mUp.fill(0.0f);
               mEven.fill(0.0f);
               mOdd.fill(0.0f);
               mUpPos = 0;
               mDownPos = 0;
            }

            /** One input sample -> two output samples (first `first`, then `second`). */
            void up(float x, float& first, float& second)
            {
               const float* w = push(mUp, mUpPos, x);
               float sum = 0.0f;
               for (int j = 0; j < S; ++j)
                  sum += mTaps[j] * (w[S + j] + w[S - 1 - j]);
               first = 2.0f * sum;
               second = w[S];
               mUpPos = mUpPos + 1 == kLength ? 0 : mUpPos + 1;
            }

            /** Two input samples (in time order) -> one output sample. */
            float down(float first, float second)
            {
               const float* even = push(mEven, mDownPos, first);
               const float* odd = push(mOdd, mDownPos, second);
               float sum = 0.5f * odd[S - 1];
               for (int j = 0; j < S; ++j)
                  sum += mTaps[j] * (even[S + j] + even[S - 1 - j]);
               mDownPos = mDownPos + 1 == kLength ? 0 : mDownPos + 1;
               return sum;
            }

         private:
            static constexpr int kLength = 2 * S;
            using History = std::array<float, 2 * kLength>; // each sample twice, so a window is contiguous

            /** Writes x as the newest sample; returns the window, oldest first, newest at [kLength - 1]. */
            static const float* push(History& history, int pos, float x)
            {
               history[static_cast<size_t>(pos)] = x;
               history[static_cast<size_t>(pos + kLength)] = x;
               return history.data() + pos + 1;
            }

            const float* mTaps; // S taps, static storage
            History mUp{};
            History mEven{};
            History mOdd{};
            int mUpPos = 0;
            int mDownPos = 0;
         };

         /** Per-channel 2x / 4x oversampling. A factor of 1 (or anything else) runs at the host rate. */
         class Oversampler
         {
         public:
            using Stage2x = HalfbandStage<16>;
            using Stage4x = HalfbandStage<5>;

            /** Host samples a factor delays a signal that goes up, through process's function, and down. */
            static constexpr int latency(int factor)
            {
               return factor == 2   ? Stage2x::kRoundTripLatency
                      : factor == 4 ? Stage2x::kRoundTripLatency + Stage4x::kSideTaps
                                    : 0;
            }

            /**
             * Host samples a factor delays a signal generated at the high rate (generate()), where
             * the last high-rate sample of each host sample falls on the host sample's time.
             */
            static constexpr int sourceLatency(int factor)
            {
               return factor == 2   ? Stage2x::kSideTaps
                      : factor == 4 ? Stage2x::kSideTaps + (Stage4x::kSideTaps + 1) / 2
                                    : 0;
            }

            /** Normalizes a control value to 1, 2 or 4. */
            static constexpr int factorOf(int setting) { return setting >= 2 ? 4 : setting == 1 ? 2
                                                                                                : 1; }

            void reset()
            {
               mStage2x.reset();
               mStage4x.reset();
               mHeld = 0.0f;
            }

            /** One host sample through `f` (float -> float) at `factor` times the rate. */
            template <class F>
            float process(float x, int factor, F&& f)
            {
               if (factor == 2)
               {
                  float a = 0.0f, b = 0.0f;
                  mStage2x.up(x, a, b);
                  const float fa = f(a);
                  return mStage2x.down(fa, f(b));
               }
               if (factor == 4)
               {
                  float a = 0.0f, b = 0.0f, q0 = 0.0f, q1 = 0.0f, q2 = 0.0f, q3 = 0.0f;
                  mStage2x.up(x, a, b);
                  mStage4x.up(a, q0, q1);
                  mStage4x.up(b, q2, q3);
                  const float f0 = f(q0);
                  const float f1 = f(q1);
                  const float f2 = f(q2);
                  const float f3 = f(q3);
                  return downFrom4x(mStage4x.down(f0, f1), mStage4x.down(f2, f3));
               }
               return f(x);
            }

            /** One host sample from `g` (() -> float), called `factor` times for consecutive high-rate samples. */
            template <class G>
            float generate(int factor, G&& g)
            {
               if (factor == 2)
               {
                  const float a = g();
                  return mStage2x.down(a, g());
               }
               if (factor == 4)
               {
                  const float q0 = g();
                  const float q1 = g();
                  const float q2 = g();
                  const float q3 = g();
                  return downFrom4x(mStage4x.down(q0, q1), mStage4x.down(q2, q3));
               }
               return g();
            }

         private:
            /** The 4x stage's round trip is a half host sample off; one 2x-rate sample of delay rounds it up. */
            float downFrom4x(float first, float second)
            {
               const float held = mHeld;
               mHeld = second;
               return mStage2x.down(held, first);
            }

            Stage2x mStage2x{ kHalfband2xTaps };
            Stage4x mStage4x{ kHalfband4xTaps };
            float mHeld = 0.0f;
         };
      } // namespace dsp
   } // namespace wasm
} // namespace bespoke
