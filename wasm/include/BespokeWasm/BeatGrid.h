/**
 * BespokeSynth WASM - The time axis of an editor
 *
 * What a view that scrolls over beats needs whatever it shows: which beat is at which x, zoom about
 * a point, and the grid that edits snap to. Header-only; the piano roll uses it (PianoRoll.h).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteScheduling.h"

#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      /** Beats across the screen: `left` is the x of `firstBeat`. */
      struct BeatAxis
      {
         float left = 0.0f;
         float width = 1.0f;
         double firstBeat = 0.0;
         double pxPerBeat = 40.0;

         /** Double: a beat far off screen must not lose the pixel it is on when it scrolls in. */
         float xOf(double beat) const { return static_cast<float>(static_cast<double>(left) + (beat - firstBeat) * pxPerBeat); }
         double beatAt(float x) const { return firstBeat + static_cast<double>(x - left) / pxPerBeat; }
         double shownBeats() const { return static_cast<double>(width) / pxPerBeat; }
         double lastBeat() const { return firstBeat + shownBeats(); }

         /** Zooms by `factor`, keeping the beat under `x` where it is. */
         void zoomAt(float x, double factor, double minPxPerBeat, double maxPxPerBeat)
         {
            const double beat = beatAt(x);
            pxPerBeat = std::clamp(pxPerBeat * factor, minPxPerBeat, std::max(minPxPerBeat, maxPxPerBeat));
            firstBeat = beat - static_cast<double>(x - left) / pxPerBeat;
         }

         /** Keeps the view within 0 .. `endBeat`. */
         void clampTo(double endBeat) { firstBeat = std::max(0.0, std::min(firstBeat, endBeat - shownBeats())); }

         /** The finest of `grid`, beats, bars, 2 bars, 4 bars, ... whose lines are `minPx` apart. */
         double lineSpacing(double grid, float minPx) const
         {
            const double least = static_cast<double>(minPx) / pxPerBeat;
            if (grid > 0.0 && grid >= least)
               return grid;
            if (1.0 >= least)
               return 1.0;
            double bars = kBeatsPerMeasure;
            while (bars < least)
               bars *= 2.0;
            return bars;
         }
      };

      struct BeatSnap
      {
         const char* label;
         double beats; // 0: off
      };
      constexpr BeatSnap kBeatSnaps[] = {
         { "Off", 0.0 },
         { "1/4", 1.0 },
         { "1/4T", 2.0 / 3.0 },
         { "1/8", 0.5 },
         { "1/8T", 1.0 / 3.0 },
         { "1/16", 0.25 },
         { "1/16T", 1.0 / 6.0 },
         { "1/32", 0.125 },
         { "1/32T", 1.0 / 12.0 },
      };
      constexpr int kBeatSnapCount = static_cast<int>(sizeof(kBeatSnaps) / sizeof(kBeatSnaps[0]));
      constexpr int kDefaultBeatSnap = 5;

      /** The grid line nearest to `beat`; without a grid the nearest 1/960, which keeps numbers short. */
      inline double snapBeat(double beat, double grid)
      {
         const double step = grid > 0.0 ? grid : 1.0 / 960.0;
         return std::round(beat / step) * step;
      }

      /** The grid line at or before `beat`. */
      inline double floorBeat(double beat, double grid)
      {
         return grid > 0.0 ? std::floor(beat / grid + 1e-6) * grid : snapBeat(beat, 0.0);
      }

   } // namespace wasm
} // namespace bespoke
