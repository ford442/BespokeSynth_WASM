/**
 * BespokeSynth WASM - Fade-out of a voice that is taken for another note (header-only, allocation-free)
 *
 * A note-on that takes a voice still sounding (the pool is full, or the same key again) must not cut
 * it: the waveform would jump. The adapter renders the old voice's next kFrames into the tail, which
 * fades them to zero, and then starts the new note on that voice from silence. mixInto() adds the
 * tail to the following blocks. Any number of steals overlap in the one ring, so a voice needs no
 * second copy of its state.
 *
 *   if (voice.active)
 *      state.tail.add(kStereo, [&](float* const* out, int count) { return render(voice, out, count); });
 *   voice = {...};
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      namespace dsp
      {

         class StealTail
         {
         public:
            /** Length of the fade: 5.8 ms at 44.1 kHz. */
            static constexpr int kFrames = 256;
            /** Most frames `render` is asked for at once. */
            static constexpr int kChunk = 64;

            /**
             * Fades out what `render(float* const* out, int count)` plays next. It overwrites both
             * channels of `out` (the second only when `stereo`) and returns the frames it wrote:
             * fewer than `count` when the voice ended.
             */
            template <typename Render>
            void add(bool stereo, Render&& render)
            {
               float left[kChunk];
               float right[kChunk];
               float* out[2] = { left, right };
               for (int done = 0; done < kFrames; done += kChunk)
               {
                  const int rendered = render(out, kChunk);
                  for (int i = 0; i < rendered; ++i)
                  {
                     // Smoothstep down: level and slope both meet the voice's own and end at zero.
                     const float t = static_cast<float>(done + i + 1) / static_cast<float>(kFrames);
                     const float gain = 1.0f - t * t * (3.0f - 2.0f * t);
                     const int at = (mPos + done + i) % kFrames;
                     mRing[0][at] += left[i] * gain;
                     mRing[1][at] += (stereo ? right[i] : left[i]) * gain;
                  }
                  if (rendered < kChunk)
                     break;
               }
               mFramesLeft = kFrames;
            }

            bool active() const { return mFramesLeft > 0; }

            /** Adds the next `count` frames of the tail; one channel gets the mid. */
            void mixInto(float* const* channels, int numChannels, int count)
            {
               const int frames = std::min(count, mFramesLeft);
               for (int i = 0; i < frames; ++i)
               {
                  if (numChannels == 2)
                  {
                     channels[0][i] += mRing[0][mPos];
                     channels[1][i] += mRing[1][mPos];
                  }
                  else
                  {
                     channels[0][i] += (mRing[0][mPos] + mRing[1][mPos]) * 0.5f;
                  }
                  mRing[0][mPos] = 0.0f;
                  mRing[1][mPos] = 0.0f;
                  mPos = (mPos + 1) % kFrames;
               }
               mFramesLeft -= frames;
            }

         private:
            float mRing[2][kFrames]{};
            int mPos = 0;
            int mFramesLeft = 0;
         };

      } // namespace dsp
   } // namespace wasm
} // namespace bespoke
