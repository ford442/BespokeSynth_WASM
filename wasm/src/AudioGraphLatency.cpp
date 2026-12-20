/**
 * BespokeSynth WASM - Audio graph processor: latency compensation
 *
 * Modules report a latency (WasmModuleAdapter::latencySamples: the vocoder's FFT frame, oversampling).
 * The plan adds it up along each path; where paths meet, the faster inputs are delayed by the
 * difference (AudioProcessPlan::audioInputDelays), so a dry signal mixed with a vocoded copy of
 * itself lines up. Each delayed input has a two-channel ring of exactly its delay.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "AudioGraphEngineInternal.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      using namespace engine_detail;

      void AudioGraphEngine::syncCompensation(const AudioProcessPlan& plan)
      {
         // Hashed every block (the list is short); a republish that keeps the delays keeps the rings.
         uint64_t signature = 1469598103934665603ull;
         if (plan.compensationFrames > 0)
         {
            for (int delay : plan.audioInputDelays)
            {
               signature ^= static_cast<uint64_t>(delay) + 0x9e3779b97f4a7c15ull;
               signature *= 1099511628211ull;
            }
         }
         if (signature == mCompensationSignature)
            return;
         mCompensationSignature = signature;
         int offset = 0;
         for (size_t i = 0; i < plan.audioInputDelays.size() && i < mCompensationOffset.size(); ++i)
         {
            const int delay = plan.audioInputDelays[i];
            mCompensationOffset[i] = delay > 0 ? offset : -1;
            mCompensationPos[i] = 0;
            offset += delay > 0 ? 2 * delay : 0;
         }
         std::fill(mCompensationArena.begin(), mCompensationArena.end(), 0.0f);
      }

      void AudioGraphEngine::delayAudioInput(const Piece& piece,
                                             size_t inputIndex,
                                             int delay,
                                             int scratchIndex,
                                             WasmAudioInput& input)
      {
         const int numSamples = piece.numSamples;
         const size_t block = static_cast<size_t>(mPreparedBlockSize);
         if (inputIndex >= mCompensationOffset.size() || mCompensationOffset[inputIndex] < 0 ||
             static_cast<size_t>(mCompensationOffset[inputIndex]) + 2u * static_cast<size_t>(delay) >
             mCompensationArena.size() ||
             (static_cast<size_t>(scratchIndex) + 1u) * 2u * block > mCompensationScratch.size())
            return;
         float* ring = mCompensationArena.data() + mCompensationOffset[inputIndex];
         float* out = mCompensationScratch.data() + static_cast<size_t>(scratchIndex) * 2u * block;
         const int start = mCompensationPos[inputIndex];
         for (int ch = 0; ch < 2; ++ch)
         {
            // A mono input keeps L in both rings, so a later stereo block finds both sides filled.
            const float* src = input.channels[ch];
            float* line = ring + ch * delay;
            float* dst = out + static_cast<size_t>(ch) * block;
            int pos = start;
            for (int i = 0; i < numSamples; ++i)
            {
               dst[i] = line[pos];
               line[pos] = src[i];
               if (++pos == delay)
                  pos = 0;
            }
         }
         mCompensationPos[inputIndex] = static_cast<int>((start + numSamples) % delay);
         input.channels[0] = out;
         input.channels[1] = input.numChannels == 2 ? out + block : out;
      }

   } // namespace wasm
} // namespace bespoke
