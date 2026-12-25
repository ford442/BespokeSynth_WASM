/**
 * BespokeSynth WASM - Allocation-free voice steal helper
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cstdint>

namespace bespoke
{
   namespace wasm
   {
      // A voice plays one (pitch, note id): two fingers on the same pitch are two voices, and a
      // note without expression (id 0) is found by its pitch alone.
      template <typename Voice>
      Voice* findGatedVoice(Voice* voices, int count, int pitch, int noteId)
      {
         for (int i = 0; i < count; ++i)
         {
            if (voices[i].gated && voices[i].pitch == pitch && voices[i].expression.noteId() == noteId)
               return &voices[i];
         }
         return nullptr;
      }

      template <typename Voice>
      Voice* allocateVoice(Voice* voices, int count, uint32_t& ageCounter, int pitch, int noteId)
      {
         if (Voice* existing = findGatedVoice(voices, count, pitch, noteId))
         {
            existing->age = ++ageCounter;
            return existing;
         }

         Voice* freeSlot = nullptr;
         Voice* oldest = &voices[0];
         for (int i = 0; i < count; ++i)
         {
            if (!voices[i].gated)
            {
               freeSlot = &voices[i];
               break;
            }
            if (voices[i].age < oldest->age)
               oldest = &voices[i];
         }

         Voice* voice = freeSlot ? freeSlot : oldest;
         voice->age = ++ageCounter;
         voice->pitch = pitch;
         return voice;
      }
   } // namespace wasm
} // namespace bespoke
