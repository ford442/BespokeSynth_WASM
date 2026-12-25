/**
 * BespokeSynth WASM - Batched 2D renderer (backend-independent geometry)
 *
 * Both GPU backends used to carry their own copy of the path, text and quad code, with a fixed
 * 65,536-vertex buffer that endFrame never checked. This class owns that geometry once: it turns
 * Renderer2D calls into a frame's vertices and draw calls, and a backend only maps
 * BatchPipeline to its programs/pipelines, uploads the vertices (growing its GPU buffer to fit)
 * and issues the draws.
 *
 * Rounded rects and circles that are filled or stroked under an axis-aligned transform become one
 * quad shaded by an SDF fragment shader (BatchPipeline::SdfShape) instead of a tessellated fan;
 * the canvas dot grid is one quad (BatchPipeline::DotGrid).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Renderer2D.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      /** Everything a backend has to be able to draw. ShaderKind maps onto a subset. */
      enum class BatchPipeline : uint8_t
      {
         Solid,
         PixelText,
         SdfText,
         SdfShape,
         DotGrid,
         KnobHighlight,
         DialTicks,
         CableGlow,
         CableCore,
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
         LiveWaveform,
         LiveSpectrum,
         AaStroke, // path strokes with analytic edge coverage (fs_aa_stroke)
         Count
      };

      BatchPipeline batchPipelineFor(ShaderKind kind);

      struct BatchDrawCall
      {
         BatchPipeline pipeline = BatchPipeline::Solid;
         uint32_t firstVertex = 0;
         uint32_t vertexCount = 0;
         bool hasScissor = false;
         float scissor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      };

      struct BatchFrameStats
      {
         uint32_t vertices = 0;
         uint32_t drawCalls = 0;
         uint32_t sdfShapes = 0; ///< fills/strokes drawn as one SDF quad
         uint32_t droppedVertices = 0; ///< over kMaxFrameVertices (never written past the buffer)
      };

      class BatchedRenderer2D : public Renderer2D
      {
      public:
         /**
          * Hard ceiling per frame (Vertex2D is 48 bytes, so 96 MB). Geometry past it is dropped and
          * counted, never uploaded past the GPU buffer; backends grow their buffer up to this.
          */
         static constexpr uint32_t kMaxFrameVertices = (1u << 21) - 2;
         // Every primitive is whole triangles, so a multiple-of-3 cap never cuts one in half.
         static_assert(kMaxFrameVertices % 3 == 0);
         static constexpr uint32_t kInitialBufferVertices = 1u << 16;

         BatchedRenderer2D();
         ~BatchedRenderer2D() override = default;

         void beginFrame(int width, int height, float pixelRatio, float time = 0.0f) override;
         void endFrame() override;

         void save() override;
         void restore() override;
         void reset() override;

         void translate(float x, float y) override;
         void rotate(float angle) override;
         void scale(float x, float y) override;
         void resetTransform() override;

         void scissor(float x, float y, float w, float h) override;
         void resetScissor() override;

         void fillColor(const Color& color) override;
         void strokeColor(const Color& color) override;
         void strokeWidth(float width) override;

         void beginPath() override;
         void moveTo(float x, float y) override;
         void lineTo(float x, float y) override;
         void bezierTo(float c1x, float c1y, float c2x, float c2y, float x, float y) override;
         void quadTo(float cx, float cy, float x, float y) override;
         void arc(float cx, float cy, float r, float a0, float a1, int dir) override;
         void arcTo(float x1, float y1, float x2, float y2, float radius) override;
         void closePath() override;

         void fill() override;
         void stroke() override;

         void rect(float x, float y, float w, float h) override;
         void roundedRect(float x, float y, float w, float h, float r) override;
         void circle(float cx, float cy, float r) override;
         void ellipse(float cx, float cy, float rx, float ry) override;
         void line(float x1, float y1, float x2, float y2) override;

         void fontSize(float size) override;
         void fontFace(const char* name) override;
         void text(float x, float y, const char* string) override;
         float textWidth(const char* string) override;
         float textHeight() const override;

         void drawQuad(ShaderKind kind, float x, float y, float w, float h) override;
         Color currentFillColor() const override { return mCurrentState.fillColor; }
         void drawDotGrid(float x, float y, float w, float h, float spacing, float originX, float originY,
                          float dotRadius) override;
         void drawCableStrip(CablePass pass, const CableStrip& strip) override;

         void setDebugMode(WebGLDebugMode mode) override { mDebugMode = mode; }
         WebGLDebugMode getDebugMode() const override { return mDebugMode; }

         /** The last finished frame (or the one being built, before endFrame). */
         const BatchFrameStats& frameStats() const { return mStats; }
         const std::vector<Vertex2D>& frameVertices() const { return mVertices; }
         const std::vector<BatchDrawCall>& frameDrawCalls() const { return mDrawCalls; }

         /** Smallest power-of-two buffer (at least kInitialBufferVertices) that holds `vertices`. */
         static uint32_t bufferCapacityFor(uint32_t vertices);

      protected:
         /** Whether this backend built `pipeline` (missing ones fall back to tessellation / Solid). */
         virtual bool hasPipeline(BatchPipeline pipeline) const = 0;
         /** Whether text() can use the SDF atlas for the current face. */
         virtual bool sdfTextAvailable() const = 0;
         /** Called from beginFrame before anything is recorded. */
         virtual void onBeginFrame() {}
         /** Upload frameVertices() and issue frameDrawCalls(); called from endFrame. */
         virtual void submitFrame() = 0;

         void setPipeline(BatchPipeline pipeline);
         /** One untransformed-uv quad under the current transform, using `pipeline`. */
         void pushQuad(BatchPipeline pipeline, float x0, float y0, float x1, float y1, float u0, float v0, float u1,
                       float v1, const Color& color, const float* shape = nullptr);

         int mWidth = 0;
         int mHeight = 0;
         float mPixelRatio = 1.0f;
         float mTime = 0.0f;
         std::string mFontName;

      private:
         struct State
         {
            float transform[6];
            Color fillColor;
            Color strokeColor;
            float strokeWidth;
            float scissor[4];
            bool hasScissor;
         };

         /** A path that is exactly one rounded rect or circle (pre-transform), kept untessellated. */
         struct PendingShape
         {
            bool active = false;
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, r = 0.0f;
         };

         /** A point of the cable being built and its distance from the cable's start. */
         struct CableJoint
         {
            float x, y;
            float along;
         };

         void flushBatch();
         void pushVertex(float x, float y, float u, float v, const Color& color, const float* shape = nullptr);
         void transformPoint(float& x, float& y) const;
         /** Tessellates a pending rounded rect / circle into path points (fallback and mixed paths). */
         void materializeShape();
         /** Fill or stroke the pending shape as one SDF quad; false when it has to be tessellated. */
         bool drawPendingShape(bool strokeMode);
         void tessellateRoundedRect(float x, float y, float w, float h, float r);
         void drawSolidQuad(float x, float y, float w, float h, const Color& color);

         BatchPipeline mCurrentPipeline = BatchPipeline::Solid;
         std::vector<Vertex2D> mVertices;
         std::vector<BatchDrawCall> mDrawCalls;
         uint32_t mCurrentBatchFirstVertex = 0;
         BatchFrameStats mStats;

         std::vector<State> mStateStack;
         State mCurrentState{};

         std::vector<float> mPathPoints;
         float mPathStartX = 0.0f;
         float mPathStartY = 0.0f;
         float mPathX = 0.0f;
         float mPathY = 0.0f;
         bool mPathHasStart = false;
         PendingShape mPendingShape;
         std::vector<CableJoint> mCableJoints; // scratch, kept for its capacity

         float mFontSize = 14.0f;
         WebGLDebugMode mDebugMode = WebGLDebugMode::Normal;
      };

   } // namespace wasm
} // namespace bespoke
