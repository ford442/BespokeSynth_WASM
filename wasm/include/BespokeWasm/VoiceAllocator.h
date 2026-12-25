/**
 * BespokeSynth WASM - Voice pool of the oscillator and the sampler (allocation-free)
 *
 * Which voice plays a note, and how long a voice outlasts its key. A Voice has `gated`, `pitch`,
 * `age`, `expression` (dsp::VoiceExpression) and `amp` (dsp::Envelope); it is free while `amp` is
 * idle. PolyVoiceAdapter has its own pool.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/dsp/Envelope.h"
#include <algorithm>
#include <cstdint>

namespace bespoke
{
   namespace wasm
   {
      /** Ramps that keep a voice from clicking: a 2 ms linear rise, and a fall of 60 dB in 15 ms. */
      constexpr float kDeclickAttackMs = 2.0f;
      constexpr float kDeclickReleaseMs = 15.0f;

      /** The amp envelope of a voice with no attack, decay or sustain of its own. */
      inline dsp::EnvelopeSettings gateEnvelope(float attackMs, float releaseMs)
      {
         return { .attackMs = attackMs, .decayMs = 1.0f, .sustain = 1.0f, .releaseMs = releaseMs };
      }

      /**
       * The voice for a new note: the one already holding this (pitch, note id), else a free one,
       * else the oldest released one, else the oldest held one. Two fingers on the same pitch are two
       * voices; a note without expression (id 0) is found by its pitch alone.
       */
      template <typename Voice>
      Voice& pickVoice(Voice* voices, int count, int pitch, int noteId)
      {
         Voice* freeVoice = nullptr;
         Voice* oldestReleased = nullptr;
         Voice* oldestHeld = nullptr;
         for (int i = 0; i < count; ++i)
         {
            Voice& voice = voices[i];
            if (voice.gated && voice.pitch == pitch && voice.expression.noteId() == noteId)
               return voice;
            if (voice.gated)
            {
               if (!oldestHeld || voice.age < oldestHeld->age)
                  oldestHeld = &voice;
            }
            else if (voice.amp.idle())
            {
               if (!freeVoice)
                  freeVoice = &voice;
            }
            else if (!oldestReleased || voice.age < oldestReleased->age)
            {
               oldestReleased = &voice;
            }
         }
         return freeVoice ? *freeVoice : (oldestReleased ? *oldestReleased : *oldestHeld);
      }

      /**
       * A new note is about to start: voices ringing on for a downstream envelope fade out now, or
       * that envelope's next attack would bring them back.
       */
      template <typename Voice>
      void endRingingVoices(Voice* voices, int count)
      {
         for (int i = 0; i < count; ++i)
         {
            if (voices[i].amp.stopPending())
               voices[i].amp.stop();
         }
      }

      /**
       * Note-off: lifts the held voices of (pitch, noteId); false when there are none. With an
       * envelope downstream (WasmAudioProcessContext::downstreamReleaseMs) the last note-off leaves
       * its voices sounding for that long, since the envelope is what fades them. While another key
       * is down that envelope stays open, so a lifted voice only waits kChordGraceMs, long enough
       * that the keys of one chord, lifted a little apart, ring together.
       */
      template <typename Voice>
      bool liftVoices(Voice* voices, int count, int pitch, int noteId, float downstreamReleaseMs, float sampleRate)
      {
         constexpr float kChordGraceMs = 30.0f;
         const auto frames = [sampleRate](float ms)
         {
            return static_cast<int>(ms * 0.001f * sampleRate);
         };
         const int grace = frames(std::min(downstreamReleaseMs, kChordGraceMs));
         bool lifted = false;
         bool anyHeld = false;
         for (int i = 0; i < count; ++i)
         {
            Voice& voice = voices[i];
            if (voice.gated && voice.pitch == pitch && voice.expression.noteId() == noteId)
            {
               voice.gated = false;
               voice.amp.stopAfter(grace);
               lifted = true;
            }
            anyHeld = anyHeld || voice.gated;
         }
         if (lifted && !anyHeld)
         {
            // The ones still in their grace ring on with the last one.
            for (int i = 0; i < count; ++i)
            {
               if (voices[i].amp.stopPending())
                  voices[i].amp.stopAfter(frames(downstreamReleaseMs));
            }
         }
         return lifted;
      }

      /** The note cables changed: no note-off will come for what is held. */
      template <typename Voice>
      void releaseHeldVoices(Voice* voices, int count)
      {
         for (int i = 0; i < count; ++i)
         {
            if (!voices[i].gated)
               continue;
            voices[i].gated = false;
            voices[i].amp.stop();
         }
      }
   } // namespace wasm
} // namespace bespoke
