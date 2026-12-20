/**
 * BespokeSynth WASM - Audio graph processor: feedback cables
 *
 * A cable that closes a loop reads its source kFeedbackDelayFrames late. Each line has a ring of
 * exactly that many frames per channel; pieces are never longer than the ring (processBlock caps
 * them when the plan has a line), so reading a piece's frames before overwriting them yields the
 * samples written one ring length earlier, whatever the host block size.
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
      using namespace engine_detail;

      namespace
      {
         constexpr size_t kRing = static_cast<size_t>(kFeedbackDelayFrames);

         uint64_t feedbackSignature(const AudioProcessPlan& plan)
         {
            uint64_t hash = 1469598103934665603ull;
            auto mix = [&hash](int64_t value)
            {
               hash ^= static_cast<uint64_t>(value);
               hash *= 1099511628211ull;
            };
            mix(static_cast<int64_t>(plan.feedbackLines.size()));
            for (const PlanFeedbackLine& line : plan.feedbackLines)
            {
               mix(line.sourceModuleId);
               mix(line.sourcePortIndex);
               mix(line.destModuleId);
               mix(line.destPortIndex);
               mix(line.delayed.audio);
            }
            return hash;
         }

         /** Copies `count` frames starting at ring frame `pos` into dst (wrapping). */
         void readRing(const float* ring, int pos, float* dst, int count)
         {
            const int first = std::min(count, kFeedbackDelayFrames - pos);
            std::memcpy(dst, ring + pos, static_cast<size_t>(first) * sizeof(float));
            if (count > first)
               std::memcpy(dst + first, ring, static_cast<size_t>(count - first) * sizeof(float));
         }

         void writeRing(float* ring, int pos, const float* src, int count)
         {
            const int first = std::min(count, kFeedbackDelayFrames - pos);
            std::memcpy(ring + pos, src, static_cast<size_t>(first) * sizeof(float));
            if (count > first)
               std::memcpy(ring, src + first, static_cast<size_t>(count - first) * sizeof(float));
         }
      }

      void AudioGraphEngine::clearFeedbackLines()
      {
         std::fill(mFeedbackRing.begin(), mFeedbackRing.end(), 0.0f);
         std::fill(mFeedbackChannels.begin(), mFeedbackChannels.end(), uint8_t{ 1 });
         mFeedbackPos = 0;
      }

      void AudioGraphEngine::syncFeedbackLines(const AudioProcessPlan& plan)
      {
         // Hashed every block (a few lines): a snapshot object can be reused in place. A republish
         // that keeps the same loops (a module added elsewhere) keeps their tails ringing.
         const uint64_t signature = feedbackSignature(plan);
         if (signature == mFeedbackSignature)
            return;
         mFeedbackSignature = signature;
         clearFeedbackLines();
      }

      void AudioGraphEngine::loadFeedbackLines(const Piece& piece)
      {
         const auto& lines = piece.plan.feedbackLines;
         const int numSamples = piece.numSamples;
         if (numSamples > kFeedbackDelayFrames || lines.size() * 2u * kRing > mFeedbackRing.size())
            return;
         for (size_t i = 0; i < lines.size(); ++i)
         {
            const PlanSignal delayed = lines[i].delayed;
            const float* ring = mFeedbackRing.data() + i * 2u * kRing;
            if (delayed.audio)
            {
               float* left = audioSlotBuffer(delayed.slot, 0, numSamples);
               float* right = audioSlotBuffer(delayed.slot, 1, numSamples);
               if (!left || !right)
                  continue;
               const uint8_t channels = i < mFeedbackChannels.size() ? mFeedbackChannels[i] : uint8_t{ 1 };
               readRing(ring, mFeedbackPos, left, numSamples);
               if (channels > 1)
                  readRing(ring + kRing, mFeedbackPos, right, numSamples);
               if (static_cast<size_t>(delayed.slot) < mSlotChannels.size())
                  mSlotChannels[static_cast<size_t>(delayed.slot)] = channels;
            }
            else if (float* buffer = modulationSlotBuffer(delayed.slot, numSamples))
            {
               readRing(ring, mFeedbackPos, buffer, numSamples);
            }
         }
      }

      void AudioGraphEngine::storeFeedbackLines(const Piece& piece, const PlanStep& step)
      {
         const AudioProcessPlan& plan = piece.plan;
         const int numSamples = piece.numSamples;
         if (numSamples > kFeedbackDelayFrames || plan.feedbackLines.size() * 2u * kRing > mFeedbackRing.size())
            return;
         for (int index : plan.sliceOf(plan.feedbackLineIndices, step.feedbackWrites))
         {
            if (index < 0 || static_cast<size_t>(index) >= plan.feedbackLines.size())
               continue;
            const PlanSignal source = plan.feedbackLines[static_cast<size_t>(index)].source;
            float* ring = mFeedbackRing.data() + static_cast<size_t>(index) * 2u * kRing;
            if (source.audio)
            {
               const float* left = audioSlotBuffer(source.slot, 0, numSamples);
               const float* right = audioSlotBuffer(source.slot, 1, numSamples);
               if (!left || !right)
                  continue;
               const int channels = audioSlotChannels(source.slot);
               writeRing(ring, mFeedbackPos, left, numSamples);
               if (channels > 1)
                  writeRing(ring + kRing, mFeedbackPos, right, numSamples);
               if (static_cast<size_t>(index) < mFeedbackChannels.size())
                  mFeedbackChannels[static_cast<size_t>(index)] = static_cast<uint8_t>(channels > 1 ? 2 : 1);
            }
            else if (const float* buffer = modulationSlotBuffer(source.slot, numSamples))
            {
               writeRing(ring, mFeedbackPos, buffer, numSamples);
            }
         }
      }

   } // namespace wasm
} // namespace bespoke
