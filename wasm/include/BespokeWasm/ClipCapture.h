/**
 * BespokeSynth WASM - Notes on their way from a recording clip player to the UI
 *
 * A `noteclip` that records does not touch its clip: the clip is immutable, and building one
 * allocates. The player hands every finished note (and, in Replace, every note it passed over)
 * to this ring, and the UI thread makes the new clip (ModuleCanvas::applyClipRecords). One
 * writer, the engine; one reader, the thread that drains it. Neither waits for the other.
 *
 * ClipRecord crosses from the AudioWorklet engine as it is, kClipRecordWords int32 words
 * (engineShared.ts, engineProcessor.js).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteExpression.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <type_traits>

namespace bespoke
{
   namespace wasm
   {
      struct ClipRecord
      {
         enum Kind : int32_t
         {
            Note = 1, // a note was played
            Erase, // Replace passed over the clip's note at `start`, `pitch`
            End, // the take is over; nothing more of it follows
         };

         int32_t moduleId = -1;
         int32_t kind = Note;
         double start = 0.0; // clip beats, as played (before quantize and swing)
         double length = 0.0;
         int32_t pitch = 60; // of the clip: what was heard, less Transpose
         float velocity = 0.0f;
         NoteExpression expression{}; // bend and slide as the note began, its highest pressure
         int16_t expressive = 0; // the note had a gesture (NoteExpression.h)
         uint16_t lost = 0; // records dropped before this one, because the ring was full
      };
      constexpr int kClipRecordWords = 12;
      static_assert(std::is_trivially_copyable_v<ClipRecord> && sizeof(ClipRecord) == kClipRecordWords * sizeof(int32_t),
                    "ClipRecord crosses the wire verbatim");

      class ClipCapture
      {
      public:
         static constexpr uint32_t kCapacity = 1024;

         /** Audio thread. A full ring drops the record and says so with the next one. */
         void push(ClipRecord record)
         {
            const uint32_t write = mWrite.load(std::memory_order_relaxed);
            const uint32_t next = (write + 1) % kCapacity;
            if (next == mRead.load(std::memory_order_acquire))
            {
               noteLost();
               return;
            }
            record.lost = mLost;
            mLost = 0;
            mRing[write] = record;
            mWrite.store(next, std::memory_order_release);
         }

         /** Audio thread: a note that could not be recorded for another reason. */
         void noteLost()
         {
            if (mLost < 0xFFFF)
               ++mLost;
         }

         /** The reading thread: up to `max` records, oldest first; returns how many. */
         int drain(ClipRecord* out, int max)
         {
            uint32_t read = mRead.load(std::memory_order_relaxed);
            const uint32_t write = mWrite.load(std::memory_order_acquire);
            int count = 0;
            while (read != write && count < max)
            {
               out[count++] = mRing[read];
               read = (read + 1) % kCapacity;
            }
            mRead.store(read, std::memory_order_release);
            return count;
         }

      private:
         std::array<ClipRecord, kCapacity> mRing{};
         std::atomic<uint32_t> mWrite{ 0 };
         std::atomic<uint32_t> mRead{ 0 };
         uint16_t mLost = 0; // audio thread
      };

   } // namespace wasm
} // namespace bespoke
