/**
 * BespokeSynth WASM - Backend-agnostic synth UI widgets
 *
 * Knobs, sliders, cables, meters, scopes and the other composite controls, drawn once
 * over the Renderer2D primitives (paths, text, transforms and drawQuad(ShaderKind)).
 * WebGPU and WebGL2 only implement those primitives; tests record them (RecordingRenderer).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Renderer2D.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {

      /**
       * The sagging quadratic every cable is drawn as. Drawing and hit testing both sample it here, so
       * a click lands on the cable the user sees, not on the straight chord between its ports.
       */
      struct CableCurve
      {
         static constexpr int kMaxSegments = 128;

         float x1, y1, x2, y2, sag;

         CableCurve(float startX, float startY, float endX, float endY, float sagFraction)
         : x1(startX)
         , y1(startY)
         , x2(endX)
         , y2(endY)
         , sag(sagFraction)
         {
         }

         /** The control point: below the midpoint by `sag` of the cable's length. */
         void control(float& cx, float& cy) const;
         void point(float t, float& x, float& y) const;
         /** Pieces that keep the polyline within a tenth of a pixel of the curve: more for a longer cable. */
         int segments() const;
         /** Distance from (px, py) to the tessellated curve (the same segments() pieces that are drawn). */
         float distanceTo(float px, float py) const;
         /** Unit vector across the curve at `t`: up on screen for a cable running right. */
         void normal(float t, float& nx, float& ny) const;
         /** Bounding box of the curve (its control polygon's hull). */
         void bounds(float& minX, float& minY, float& maxX, float& maxY) const;
      };

      struct Cable
      {
         CableCurve curve;
         Color color;
         float thickness;
         /** A feedback cable (the engine delays it one quantum). */
         bool dashed = false;
         /**
          * A signal drawn along the cable instead of its plain curve: `waveCount` (2 to
          * CableCurve::kMaxSegments + 1) values, the first at the source end, each moving the
          * centre line `waveHeight` px per unit across the curve (positive is up on a cable running
          * right). The ends are tapered so the cable still meets its ports.
          */
         const float* wave = nullptr;
         int waveCount = 0;
         float waveHeight = 0.0f;
      };

      class WidgetPainter
      {
      public:
         explicit WidgetPainter(Renderer2D& renderer)
         : mRenderer(renderer)
         {
         }

         void drawKnob(float cx, float cy, float radius, float value, const Color& bgColor, const Color& fgColor);
         /** Every cable of the scene at once: all glows, then all cores, so two batches in total. */
         void drawCables(const Cable* cables, size_t count);
         void drawSlider(float x, float y, float w, float h, float value, const Color& bgColor, const Color& fgColor);
         void drawVUMeter(float x, float y, float w, float h, float level, const Color& lowColor, const Color& highColor);

         // The controls below take their base color from the renderer's current fill color.
         void drawButton(float x, float y, float w, float h, const char* label, bool pressed, bool hover);
         void drawToggle(float x, float y, float w, float h, bool state);
         void drawFader(float x, float y, float w, float h, float value);
         void drawModWheel(float x, float y, float w, float h, float value);
         void drawADSR(float x, float y, float w, float h, float a, float d, float s, float r);
         void drawWaveform(float x, float y, float w, float h, const float* data, int count, bool filled);
         /** A trace of `count` samples in `color`, +/-1 reaching 0.45 h from the middle. */
         void drawTrace(float x, float y, float w, float h, const float* data, int count, const Color& color);
         /**
          * A live scope of `window` (AudioAnalysis::kFftSize samples): fs_live_waveform where the
          * backend has it, else a trace over the same background.
          */
         void drawLiveScope(float x, float y, float w, float h, const float* window, const Color& color);
         /** A live spectrum of `window`: fs_live_spectrum, else a CPU transform and drawSpectrum. */
         void drawLiveSpectrumOf(float x, float y, float w, float h, const float* window);
         void drawSpectrum(float x, float y, float w, float h, const float* data, int count);
         void drawScope(float x, float y, float w, float h, const float* data, int count);
         void drawPanel(float x, float y, float w, float h, bool bordered);
         void drawLED(float x, float y, float w, float h, bool on);
         void drawProgressBar(float x, float y, float w, float h, float value);

         void drawXYPad(float x, float y, float w, float h, float cx, float cy);
         void drawFilterResponse(float x, float y, float w, float h);
         /**
          * A magnitude response: `gainDb[i]` at evenly spaced (log-frequency) points, +/- `rangeDb`
          * full scale, over a panel with 0 dB and +/- rangeDb / 2 guide lines (EQ, filters).
          */
         void drawResponseCurve(float x, float y, float w, float h, const float* gainDb, int count, float rangeDb,
                                const Color& color);
         void drawLFOWaveform(float x, float y, float w, float h);
         void drawSequencerStep(float x, float y, float w, float h, bool active);
         void drawPianoKey(float x, float y, float w, float h, bool black, bool pressed);
         void drawCircularScope(float x, float y, float w, float h);

      private:
         Renderer2D& mRenderer;
      };

   } // namespace wasm
} // namespace bespoke
