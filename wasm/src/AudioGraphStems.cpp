/**
 * BespokeSynth WASM - Audio graph processor: stem taps for recording
 *
 * A take records the master output and, per armed module, that module's main Audio output
 * ("stem"). The engine copies each tapped module's output into a planar stereo buffer as its
 * step runs; the host reads the buffers after processBlock (the AudioWorklet engine processor,
 * or the main-thread players through bespoke_get_stem_buffer) and streams them to the take
 * writer next to the master. See docs/wasm/samples.md#recording.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <algorithm>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      int AudioGraphEngine::setStemTaps(const int* moduleIds, int count)
      {
         int kept = 0;
         int ids[kMaxStemTaps];
         for (int i = 0; moduleIds && i < count && kept < kMaxStemTaps; ++i)
         {
            const int id = moduleIds[i];
            if (id < 0 || std::find(ids, ids + kept, id) != ids + kept)
               continue;
            ids[kept++] = id;
         }
         if (kept > 0 && mStemArena.empty())
            mStemArena.assign(static_cast<size_t>(kMaxStemTaps) * 2u * static_cast<size_t>(kMaxBlockSize), 0.0f);
         for (int i = 0; i < kMaxStemTaps; ++i)
            mStemModules[i] = i < kept ? ids[i] : -1;
         // A new take starts from silence, not from the previous take's last block.
         std::fill(mStemArena.begin(), mStemArena.end(), 0.0f);
         mStemCount = kept;
         return kept;
      }

      int AudioGraphEngine::stemTapModule(int stem) const
      {
         return stem >= 0 && stem < mStemCount ? mStemModules[stem] : -1;
      }

      float* AudioGraphEngine::stemBuffer(int stem, int channel)
      {
         if (stem < 0 || stem >= mStemCount || channel < 0 || channel > 1 || mStemArena.empty())
            return nullptr;
         return mStemArena.data() + (static_cast<size_t>(stem) * 2u + static_cast<size_t>(channel)) * kMaxBlockSize;
      }

      const float* AudioGraphEngine::stemChannel(int stem, int channel) const
      {
         return const_cast<AudioGraphEngine*>(this)->stemBuffer(stem, channel);
      }

      void AudioGraphEngine::captureStem(const Piece& piece, int moduleId, float* const* channels, int numChannels)
      {
         for (int stem = 0; stem < mStemCount; ++stem)
         {
            if (mStemModules[stem] != moduleId)
               continue;
            if (piece.offset < 0 || piece.offset + piece.numSamples > kMaxBlockSize)
               return;
            const size_t bytes = static_cast<size_t>(piece.numSamples) * sizeof(float);
            float* left = stemBuffer(stem, 0) + piece.offset;
            float* right = stemBuffer(stem, 1) + piece.offset;
            std::memcpy(left, channels[0], bytes);
            std::memcpy(right, numChannels > 1 && channels[1] ? channels[1] : channels[0], bytes);
            return;
         }
      }
   } // namespace wasm
} // namespace bespoke
