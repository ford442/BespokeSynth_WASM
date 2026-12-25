/**
 * BespokeSynth WASM - 2D Renderer abstraction
 * Shared interface for WebGPU and WebGL2 backends
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Forward declarations for context types used by the renderer factories.
// These classes are intentionally defined in the *global* namespace (their headers
// do not wrap them in bespoke::wasm). Forwarding here lets us expose the tiny
// creation helpers from this header without WasmBridge / call sites needing to
// #include the concrete renderer headers (WebGPURenderer.h, WebGL2Renderer.h).
class WebGPUContext;
class WebGL2Context;

namespace bespoke
{
   namespace wasm
   {

      struct Color
      {
         float r, g, b, a;

         Color()
         : r(1.0f)
         , g(1.0f)
         , b(1.0f)
         , a(1.0f)
         {
         }
         Color(float r, float g, float b, float a = 1.0f)
         : r(r)
         , g(g)
         , b(b)
         , a(a)
         {
         }

         static Color fromRGBA8(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
         {
            return Color(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
         }
      };

      struct Vertex2D
      {
         float x, y;
         float u, v;
         Color color;
         /**
          * Per-shape parameters, in px. SDF shapes: half width, half height, corner radius, stroke
          * width. Dot grid: cell width, cell height, dot radius. Cables: core half width, length,
          * dash period. Widget quads: width, height.
          */
         float shape[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      };

      /** The widget fragment shaders both backends implement (render2d.wgsl and its GLSL port). */
      enum class ShaderKind : uint8_t
      {
         Solid,
         KnobHighlight,
         DialTicks,
         SliderTrack,
         SliderFill,
         SliderHandle,
         Button,
         ButtonHover,
         ToggleSwitch,
         ToggleThumb,
         VUMeter,
         ADSRGrid,
         PanelBackground,
         PanelBordered,
         LEDOn,
         LEDOff,
         SpectrumBar,
         SpectrumPeak,
         ProgressBar,
         ModWheel,
         ScopeGrid,
         FaderGroove,
         FaderCap,
         Count
      };

      /** A cable is drawn twice: every glow of the scene first, then every core on top. */
      enum class CablePass : uint8_t
      {
         Glow,
         Core,
      };

      /** One continuous cable: a polyline in the current transform and how to stroke it. */
      struct CableStrip
      {
         const float* points = nullptr; ///< x, y pairs
         int count = 0; ///< points, not floats
         float halfWidth = 1.0f; ///< of the core; the glow reaches further
         Color color;
         float dashPeriod = 0.0f; ///< px from dash to dash along the cable; 0 = solid
      };

      enum class RendererBackendType
      {
         WebGPU = 0,
         WebGL2 = 1
      };

      enum class WebGLDebugMode
      {
         Normal = 0,
         Wireframe = 1,
         ConnectionDebug = 2,
         SimplifiedModules = 3
      };

      /**
 * NanoVG-like immediate-mode 2D renderer interface: paths, text, transforms, scissor and
 * shader quads. ModuleCanvas renders through this API; composite
 * widgets (knobs, sliders, cables, meters) go through WidgetPainter on top of it.
 */
      class Renderer2D
      {
      public:
         virtual ~Renderer2D() = default;

         virtual RendererBackendType getBackendType() const = 0;

         virtual bool initialize() = 0;

         /**
          * After initialize(): `onReady(ok, error)` runs once the pipelines a first frame is made of
          * exist (or one of them failed), and `onProgress` each time a later one arrives, so the
          * caller can draw again. A backend that compiles in initialize() is ready at once.
          */
         virtual void whenReady(std::function<void(bool ok, const std::string& error)> onReady,
                                std::function<void()> onProgress)
         {
            (void)onProgress;
            if (onReady)
               onReady(true, std::string());
         }
         /** Pipelines still compiling; what they draw is missing from a frame until this is 0. */
         virtual int pendingPipelines() const { return 0; }

         virtual void beginFrame(int width, int height, float pixelRatio, float time = 0.0f) = 0;
         virtual void endFrame() = 0;

         virtual void save() = 0;
         virtual void restore() = 0;
         virtual void reset() = 0;

         virtual void translate(float x, float y) = 0;
         virtual void rotate(float angle) = 0;
         virtual void scale(float x, float y) = 0;
         virtual void resetTransform() = 0;

         virtual void scissor(float x, float y, float w, float h) = 0;
         virtual void resetScissor() = 0;

         virtual void fillColor(const Color& color) = 0;
         virtual void strokeColor(const Color& color) = 0;
         virtual void strokeWidth(float width) = 0;

         virtual void beginPath() = 0;
         virtual void moveTo(float x, float y) = 0;
         virtual void lineTo(float x, float y) = 0;
         virtual void bezierTo(float c1x, float c1y, float c2x, float c2y, float x, float y) = 0;
         virtual void quadTo(float cx, float cy, float x, float y) = 0;
         virtual void arc(float cx, float cy, float r, float a0, float a1, int dir) = 0;
         virtual void arcTo(float x1, float y1, float x2, float y2, float radius) = 0;
         virtual void closePath() = 0;

         virtual void fill() = 0;
         virtual void stroke() = 0;

         virtual void rect(float x, float y, float w, float h) = 0;
         virtual void roundedRect(float x, float y, float w, float h, float r) = 0;
         virtual void circle(float cx, float cy, float r) = 0;
         virtual void ellipse(float cx, float cy, float rx, float ry) = 0;
         virtual void line(float x1, float y1, float x2, float y2) = 0;

         virtual void fontSize(float size) = 0;
         virtual void fontFace(const char* name) = 0;
         virtual void text(float x, float y, const char* string) = 0;
         virtual float textWidth(const char* string) = 0;
         virtual float textHeight() const = 0;

         /**
    * One quad shaded by `kind`'s fragment shader, tinted with the current fill color, under
    * the current transform and scissor. Composite widgets are built from this and the path
    * calls above by WidgetPainter; backends only map kinds to their pipelines.
    */
         virtual void drawQuad(ShaderKind kind, float x, float y, float w, float h) = 0;
         virtual Color currentFillColor() const = 0;

         /**
          * Dots of radius `dotRadius` every `spacing` px, one of them at (originX, originY), clipped to
          * the rect, in the current fill color. The GPU backends draw this as a single shader quad; this
          * fallback (CPU / recording renderers) draws the circles and stops at 20,000 of them.
          */
         virtual void drawDotGrid(float x, float y, float w, float h, float spacing, float originX, float originY,
                                  float dotRadius)
         {
            if (!(spacing > 0.5f) || !(w > 0.0f) || !(h > 0.0f))
               return;
            const float startX = originX - spacing * static_cast<float>(static_cast<long>((originX - x) / spacing));
            const float startY = originY - spacing * static_cast<float>(static_cast<long>((originY - y) / spacing));
            int budget = 20000;
            for (float gx = startX < x ? startX + spacing : startX; gx <= x + w && budget > 0; gx += spacing)
            {
               for (float gy = startY < y ? startY + spacing : startY; gy <= y + h && budget > 0; gy += spacing)
               {
                  circle(gx, gy, dotRadius);
                  fill();
                  --budget;
               }
            }
         }

         /**
          * One pass of a cable. The batched backends build a single mitred strip with the distance
          * along and across it in the vertices, so consecutive cables of one pass share a draw call;
          * this fallback strokes the core as a path and has no glow.
          */
         virtual void drawCableStrip(CablePass pass, const CableStrip& strip)
         {
            if (pass != CablePass::Core || strip.count < 2)
               return;
            strokeColor(strip.color);
            strokeWidth(strip.halfWidth * 2.0f);
            beginPath();
            moveTo(strip.points[0], strip.points[1]);
            for (int i = 1; i < strip.count; ++i)
               lineTo(strip.points[i * 2], strip.points[i * 2 + 1]);
            stroke();
         }

         // Live output analyzer (AudioAnalysis ring). A backend that analyses on the GPU
         // draws straight from its own buffers and returns true; otherwise it returns
         // false and the caller falls back to WidgetPainter::drawWaveform/drawSpectrum with CPU data.
         virtual bool drawLiveWaveform(float x, float y, float w, float h, const Color& traceColor)
         {
            (void)x;
            (void)y;
            (void)w;
            (void)h;
            (void)traceColor;
            return false;
         }
         /**
          * The same two draws from AudioAnalysis::kFftSize samples the caller gives (a
          * module's tap), all of them shown. False when this backend cannot, or has no window
          * left this frame.
          */
         virtual bool drawLiveWaveformWindow(float x, float y, float w, float h, const float* window,
                                             const Color& traceColor)
         {
            (void)x;
            (void)y;
            (void)w;
            (void)h;
            (void)window;
            (void)traceColor;
            return false;
         }
         virtual bool drawLiveSpectrumWindow(float x, float y, float w, float h, const float* window)
         {
            (void)x;
            (void)y;
            (void)w;
            (void)h;
            (void)window;
            return false;
         }
         virtual bool drawLiveSpectrum(float x, float y, float w, float h)
         {
            (void)x;
            (void)y;
            (void)w;
            (void)h;
            return false;
         }

         virtual void setDebugMode(WebGLDebugMode mode) { (void)mode; }
         virtual WebGLDebugMode getDebugMode() const { return WebGLDebugMode::Normal; }
      };

      // Small factories (declared inside the namespace for the return/usage style of the rest of the
      // wasm code, but the parameter types refer to the global-namespace forwards above).
      std::unique_ptr<Renderer2D> createWebGPURenderer(WebGPUContext& context);
      std::unique_ptr<Renderer2D> createWebGL2Renderer(WebGL2Context& context);

   } // namespace wasm
} // namespace bespoke
