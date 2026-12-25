/**
 * BespokeSynth WASM - Beat-time helpers for sequencers and note effects
 *
 * A step grid that visits each step once however the blocks fall, pending note-offs, and a
 * hold queue for notes that play later than they arrive. Fixed storage: all of it lives in a
 * module's runtime state and nothing allocates.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteProcessorUtil.h"
#include <cmath>
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {
      /** The transport has no time signature: a measure is four beats. */
      constexpr double kBeatsPerMeasure = 4.0;
      /** Beat positions are sums of block lengths, so a step on a block edge needs some slack. */
      constexpr double kBeatSlack = 1e-7;

      /**
       * fn(index, beat) for every step `index * stepBeats + offsetBeats` inside
       * [beatStart, beatEnd). Consecutive blocks visit each step exactly once.
       */
      template <typename Fn>
      void forEachGridStep(double beatStart, double beatEnd, double stepBeats, double offsetBeats, Fn&& fn)
      {
         if (!(stepBeats > 0.0))
            return;
         long long index = static_cast<long long>(std::ceil((beatStart - offsetBeats - kBeatSlack) / stepBeats));
         for (;; ++index)
         {
            const double beat = static_cast<double>(index) * stepBeats + offsetBeats;
            if (beat >= beatEnd - kBeatSlack)
               return;
            fn(index, beat);
         }
      }

      /** index modulo length, never negative. */
      inline int wrapStep(long long index, int length)
      {
         const long long wrapped = index % length;
         return static_cast<int>(wrapped < 0 ? wrapped + length : wrapped);
      }

      /** The beat an input note arrives at: its own, or its frame's. */
      inline double noteBeat(const WasmNoteProcessBlock& block, const WasmNoteEvent& note)
      {
         if (note.timeBeats >= 0.0)
            return note.timeBeats;
         return block.beatStart + static_cast<double>(note.frameOffset) * block.bpm / (60.0 * block.sampleRate);
      }

      /** Note-offs due later. Emit them with release() before anything else at a later beat. */
      template <int Capacity>
      class NoteOffQueue
      {
      public:
         /** Sends every off due at or before `beat`, earliest first. */
         void release(NoteWriter& writer, double beat)
         {
            for (;;)
            {
               int next = -1;
               for (int i = 0; i < mCount; ++i)
               {
                  if (mOffs[i].beat <= beat + kBeatSlack && (next < 0 || mOffs[i].beat < mOffs[next].beat))
                     next = i;
               }
               // A full buffer keeps the off for the next call rather than losing it.
               if (next < 0 || writer.count >= writer.max)
                  return;
               writer.atBeat(mOffs[next].beat);
               writer.push(mOffs[next].pitch, 0.0f, false, mOffs[next].channel, mOffs[next].port);
               remove(next);
            }
         }

         /**
          * A note-on at `beat` that ends at `offBeat`. A note already sounding on the same pitch,
          * channel and port is ended first, so the new one is a clean retrigger.
          */
         void play(NoteWriter& writer, int pitch, float velocity, double beat, double offBeat, int port = 0, int channel = 0)
         {
            end(writer, pitch, beat, port, channel);
            writer.atBeat(beat);
            // A full queue could never end this note, so it is not started.
            if (mCount >= Capacity || writer.count >= writer.max)
               return;
            writer.push(pitch, velocity, true, channel, port);
            mOffs[mCount++] = { offBeat, pitch, port, channel };
         }

         /** Ends everything sounding now, at `beat` (a mute or a clear). */
         void releaseAll(NoteWriter& writer, double beat)
         {
            writer.atBeat(beat);
            while (mCount > 0 && writer.count < writer.max)
            {
               writer.push(mOffs[mCount - 1].pitch, 0.0f, false, mOffs[mCount - 1].channel, mOffs[mCount - 1].port);
               --mCount;
            }
         }

         /** Ends the sounding note on this pitch, channel and port (if any) at `beat`. */
         void end(NoteWriter& writer, int pitch, double beat, int port = 0, int channel = 0)
         {
            for (int i = 0; i < mCount; ++i)
            {
               if (mOffs[i].pitch != pitch || mOffs[i].port != port || mOffs[i].channel != channel)
                  continue;
               writer.atBeat(beat);
               writer.push(pitch, 0.0f, false, channel, port);
               remove(i);
               return;
            }
         }

         int size() const { return mCount; }

         /**
          * The transport stopped and restarts at beat 0: every off is due at once, so a note a
          * synth still has gated is ended when it plays again.
          */
         void rewind()
         {
            for (int i = 0; i < mCount; ++i)
               mOffs[i].beat = 0.0;
         }

      private:
         struct Off
         {
            double beat;
            int pitch;
            int port;
            int channel;
         };

         void remove(int index) { mOffs[index] = mOffs[--mCount]; }

         Off mOffs[Capacity]{};
         int mCount = 0;
      };

      /**
       * The notes one block starts, gathered row by row and then played in time order, so
       * a note-off from one row cannot fall after another row's note-on on the same beat.
       */
      template <int Capacity>
      class NoteStarts
      {
      public:
         void add(double beat, double offBeat, int pitch, float velocity, int port = 0)
         {
            if (mCount >= Capacity)
               return;
            int at = mCount++;
            for (; at > 0 && mStarts[at - 1].beat > beat; --at)
               mStarts[at] = mStarts[at - 1];
            mStarts[at] = { beat, offBeat, pitch, velocity, port };
         }

         template <int Offs>
         void play(NoteWriter& writer, NoteOffQueue<Offs>& offs)
         {
            playThrough(writer, offs, 1.0e300, [](int)
                        {
                           return false;
                        });
         }

         /**
          * Plays the gathered notes not yet played that start at or before `beat`, skipping
          * the pitches `skip` names. For a module that merges them with its input.
          */
         template <int Offs, typename Skip>
         void playThrough(NoteWriter& writer, NoteOffQueue<Offs>& offs, double beat, Skip&& skip)
         {
            for (; mNext < mCount && mStarts[mNext].beat <= beat; ++mNext)
            {
               const Start& start = mStarts[mNext];
               if (skip(start.pitch))
                  continue;
               offs.release(writer, start.beat);
               offs.play(writer, start.pitch, start.velocity, start.beat, start.offBeat, start.port);
            }
         }

      private:
         struct Start
         {
            double beat;
            double offBeat;
            int pitch;
            float velocity;
            int port;
         };

         Start mStarts[Capacity];
         int mCount = 0;
         int mNext = 0;
      };

      /** After a block's note-ons: the offs that fall inside it (one on its end belongs to the next). */
      template <int Capacity>
      void releaseBlock(NoteWriter& writer, NoteOffQueue<Capacity>& offs, double beatEnd)
      {
         offs.release(writer, beatEnd - 2.0 * kBeatSlack);
      }

      /** Events that play later than they arrive (delayer, humanizer). */
      template <int Capacity>
      class NoteHoldQueue
      {
      public:
         /** Plays `event` at `beat`; dropped when the queue is full. */
         bool hold(const WasmNoteEvent& event, double beat)
         {
            if (mCount >= Capacity)
               return false;
            mHeld[mCount++] = { beat, mOrder++, event };
            return true;
         }

         /** Room left, so a caller can keep a note-on and its note-off together. */
         int space() const { return Capacity - mCount; }

         /**
          * Forgets the queued note-ons of `pitch` (of one gesture, when `noteId` names one): for a
          * release that could not be queued and went out ahead of them.
          */
         void cancelNoteOns(int pitch, int noteId)
         {
            int kept = 0;
            for (int i = 0; i < mCount; ++i)
            {
               const WasmNoteEvent& event = mHeld[i].event;
               if (isNoteOn(event) && event.pitch == pitch && (noteId == 0 || event.noteId == noteId))
                  continue;
               mHeld[kept++] = mHeld[i];
            }
            mCount = kept;
         }

         /**
          * The transport stopped: what has not sounded is dropped, and the releases of what has
          * are due at beat 0, where it restarts.
          */
         void stop()
         {
            bool keep[Capacity] = {};
            for (int i = 0; i < mCount; ++i)
            {
               if (!isNoteOff(mHeld[i].event))
                  continue;
               keep[i] = true;
               // A release queued behind its own note-on goes with it.
               for (int j = 0; j < mCount && keep[i]; ++j)
               {
                  const WasmNoteEvent& other = mHeld[j].event;
                  keep[i] = !(isNoteOn(other) && other.pitch == mHeld[i].event.pitch &&
                              other.noteId == mHeld[i].event.noteId && before(mHeld[j], mHeld[i]));
               }
            }
            int kept = 0;
            for (int i = 0; i < mCount; ++i)
            {
               if (!keep[i])
                  continue;
               mHeld[kept] = mHeld[i];
               mHeld[kept++].beat = 0.0;
            }
            mCount = kept;
         }

         /** Sends everything due before `beatEnd`, by beat and then arrival. */
         void release(NoteWriter& writer, double beatEnd)
         {
            for (;;)
            {
               int next = -1;
               for (int i = 0; i < mCount; ++i)
               {
                  if (mHeld[i].beat >= beatEnd - kBeatSlack)
                     continue;
                  if (next < 0 || before(mHeld[i], mHeld[next]))
                     next = i;
               }
               if (next < 0 || writer.count >= writer.max)
                  return;
               writer.atBeat(mHeld[next].beat);
               writer.forward(mHeld[next].event);
               mHeld[next] = mHeld[--mCount];
            }
         }

      private:
         struct Held
         {
            double beat;
            uint32_t order;
            WasmNoteEvent event;
         };

         static bool before(const Held& a, const Held& b)
         {
            return a.beat < b.beat || (a.beat == b.beat && static_cast<int32_t>(a.order - b.order) < 0);
         }
         static bool isNote(const WasmNoteEvent& event) { return !isExpressionEvent(event) && !isPitchBendEvent(event); }
         static bool isNoteOn(const WasmNoteEvent& event) { return isNote(event) && event.isNoteOn; }
         static bool isNoteOff(const WasmNoteEvent& event) { return isNote(event) && !event.isNoteOn; }

         Held mHeld[Capacity]{};
         int mCount = 0;
         uint32_t mOrder = 0;
      };

      /** A small deterministic generator for the modules that roll dice. */
      struct NoteRandom
      {
         uint32_t state = 0x2545f491u;

         /** Uniform in [0, 1). */
         float next()
         {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return static_cast<float>(state >> 8) / 16777216.0f;
         }

         float between(float low, float high) { return low + (high - low) * next(); }
      };

   } // namespace wasm
} // namespace bespoke
