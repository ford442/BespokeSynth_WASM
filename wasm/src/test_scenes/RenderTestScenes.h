/**
 * BespokeSynth WASM - Render-test scenes that are drawn rather than patched
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

namespace bespoke
{
   namespace wasm
   {
      class Renderer2D;

      /** ?renderTest=3: clip rects, every widget at three sizes, and cables, instead of the canvas. */
      void drawPrimitivesTestScene(Renderer2D& renderer, float width, float height);

   } // namespace wasm
} // namespace bespoke
