/**
 * BespokeSynth WASM - when to draw a frame
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

namespace bespoke::wasm
{
   /**
    * Decides, once per host animation frame, whether the canvas is drawn. Pure logic over three facts
    * and a clock, so unit tests drive it without a renderer.
    *
    *  - dirty:     the canvas changed since the last frame (input, a control, a publish, a resize)
    *  - animating: a time-based animation runs that needs every frame (the tooltip dwell)
    *  - live:      a meter or the analyzer moves without input; it gets frames at `liveHz`, not every one
    *
    * With none of the three the answer is no, however many animation frames the host offers.
    */
   class RedrawGovernor
   {
   public:
      static constexpr float kDefaultLiveHz = 30.0f;
      static constexpr float kMinLiveHz = 1.0f;
      static constexpr float kMaxLiveHz = 240.0f;

      /** The next frame is drawn regardless (first frame, resize, renderer swap, theme change). */
      void request() { mForced = true; }

      void setLiveHz(float hz)
      {
         if (!(hz >= kMinLiveHz))
            hz = kMinLiveHz;
         if (hz > kMaxLiveHz)
            hz = kMaxLiveHz;
         mLiveHz = hz;
      }
      float liveHz() const { return mLiveHz; }

      bool shouldDraw(bool dirty, bool animating, bool live, double nowMs) const
      {
         if (mForced || dirty || animating)
            return true;
         if (!live)
            return false;
         // A host frame comes a little early or late of the period; half a host frame of slack keeps a
         // 30 Hz cap from alternating between 60 and 30 on a 60 Hz display.
         const double periodMs = 1000.0 / static_cast<double>(mLiveHz);
         return nowMs - mLastDrawMs >= periodMs - kSlackMs;
      }

      void noteDrawn(double nowMs)
      {
         mForced = false;
         mLastDrawMs = nowMs;
         ++mDrawn;
      }
      void noteSkipped() { ++mSkipped; }

      void resetCounters()
      {
         mDrawn = 0;
         mSkipped = 0;
      }

      bool forced() const { return mForced; }
      unsigned long drawnCount() const { return mDrawn; }
      unsigned long skippedCount() const { return mSkipped; }

   private:
      static constexpr double kSlackMs = 4.0;
      bool mForced = true;
      float mLiveHz = kDefaultLiveHz;
      double mLastDrawMs = -1.0e12;
      unsigned long mDrawn = 0;
      unsigned long mSkipped = 0;
   };
}
