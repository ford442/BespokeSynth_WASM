/**
 * BespokeSynth WASM - When the notes of a clip sound
 *
 * The part of a clip that plays, and what quantize and swing make of the beats in it. Both are
 * amounts applied while the clip plays: the notes keep the timing they were written or played
 * with. Quantize comes first, then swing. Neither changes the order of two notes, so the player
 * can walk the clip front to back whatever a control or a cable does to the amounts.
 *
 * The clip player, the recorder and the piano roll read the same functions.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/NoteScheduling.h"

#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      /** What decides where the clip's notes fall. */
      struct ClipRegion
      {
         double start = 0.0; // clip beats
         double length = 0.0; // 0: nothing to play
         double swing = 0.0;
         double grid = 0.5; // beats of one swung step
         double quantize = 0.0; // 0: as played .. 1: on the grid
         double quantizeGrid = 0.25; // beats
         bool loop = true;

         bool operator==(const ClipRegion&) const = default;

         /** The furthest quantize moves a note. */
         double reach() const { return 0.5 * quantizeGrid * quantize; }
      };

      /**
       * Swing: the first step of each pair of grid steps gets longer and the second shorter (1 makes
       * them 3:1), and what lies inside a step moves with it. An uneven end of the region has no
       * pair and stays straight. `x` counts from the region's start.
       */
      inline double swungBeat(const ClipRegion& region, double x)
      {
         const double pair = 2.0 * region.grid;
         const double base = std::floor(x / pair) * pair;
         if (region.swing <= 0.0 || base + pair > region.length + kBeatSlack)
            return x;
         const double into = x - base;
         const double stretch = 0.5 * region.swing;
         return into < region.grid ? base + into * (1.0 + stretch)
                                   : base + region.grid * (1.0 + stretch) + (into - region.grid) * (1.0 - stretch);
      }

      inline double unswungBeat(const ClipRegion& region, double x)
      {
         const double pair = 2.0 * region.grid;
         const double base = std::floor(x / pair) * pair;
         if (region.swing <= 0.0 || base + pair > region.length + kBeatSlack)
            return x;
         const double into = x - base;
         const double stretch = 0.5 * region.swing;
         const double first = region.grid * (1.0 + stretch);
         return into < first ? base + into / (1.0 + stretch) : base + region.grid + (into - first) / (1.0 - stretch);
      }

      /** `x` beats into the region, moved towards the nearest grid line (the region's end is one). */
      inline double quantizedBeat(const ClipRegion& region, double x)
      {
         if (region.quantize <= 0.0)
            return x;
         const double line = std::min(std::round(x / region.quantizeGrid) * region.quantizeGrid, region.length);
         return region.quantize >= 1.0 ? line : x + region.quantize * (line - x);
      }

      /** Where a note of the region sounds, in beats from the start of the pass it sounds in. */
      struct ClipNotePlace
      {
         double from = 0.0;
         double to = 0.0;
         /** It was played just before the loop point and its grid line is the next pass's start. */
         bool nextPass = false;
      };

      inline ClipNotePlace placeClipNote(const ClipRegion& region, double noteStart, double noteEnd)
      {
         const double raw = std::max(0.0, noteStart - region.start);
         const double length = noteEnd - region.start - raw;
         ClipNotePlace place;
         double x = quantizedBeat(region, raw);
         if (x >= region.length - kBeatSlack)
         {
            place.nextPass = region.loop;
            x = region.loop ? 0.0 : raw;
         }
         place.from = swungBeat(region, x);
         place.to = swungBeat(region, std::clamp(x + length, 0.0, region.length));
         return place;
      }

   } // namespace wasm
} // namespace bespoke
