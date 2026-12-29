/**
 * BespokeSynth WASM - Batched 2D renderer (backend-independent geometry)
 *
 * Turns Renderer2D calls into a frame's geometry and draw calls once, for both GPU backends: a
 * backend only maps BatchPipeline to its programs/pipelines, uploads the frame (growing its GPU
 * buffer to fit) and issues the draws.
 *
 * Nearly everything on the canvas is one QuadInstance: a flat rect, a rounded rect or circle, a
 * path stroke, a widget or a glyph. BatchPipeline::Quad draws nearly all of them, picking the
 * shading by the instance's kind, so they are drawn in the order they were recorded without a
 * pipeline change between them; the few widgets with a longer shader have their own
 * (BatchPipeline::Widget). Cables are CableSegments, drawn twice (glow, then core); only filled
 * paths are triangles.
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

      /** Everything a backend has to be able to draw (Render2DShaders.h has the entry points). */
      enum class BatchPipeline : uint8_t
      {
         Quad, ///< shapes, strokes, sliders and SDF text, by QuadInstance::kind
         Widget, ///< every other widget, by QuadInstance::kind
         Solid, ///< filled paths, and everything in wireframe debug mode
         CableGlow,
         CableCore,
         DotGrid,
         PixelText, ///< 5x7 fallback font
         LiveWaveform,
         LiveSpectrum,
         Count
      };

      /** The arrays a frame is made of; a pipeline draws from one of them. */
      enum class VertexStream : uint8_t
      {
         Quads, ///< QuadInstance, four corners each
         Cables, ///< CableSegment, four corners each
         Triangles, ///< Vertex2D, a triangle list
         Count
      };

      VertexStream batchPipelineStream(BatchPipeline pipeline);

      /** Which of the two quad pipelines has the shading of `kind`. */
      BatchPipeline batchPipelineFor(ShaderKind kind);

      /** RGBA, 8 bits a channel (unorm8x4), as the canvas stores it. */
      struct PackedColor
      {
         uint8_t r = 0, g = 0, b = 0, a = 0;

         PackedColor() = default;
         explicit PackedColor(const Color& color);
      };

      /** What a quad is: the ShaderKind values, then the kinds only the renderer records. */
      enum class QuadKind : uint16_t
      {
         Solid = static_cast<uint16_t>(ShaderKind::Solid), ///< a flat rect, hard edges
         Shape = static_cast<uint16_t>(ShaderKind::Count), ///< rounded rect or circle, filled or stroked
         Stroke, ///< one piece of a stroked path
         Text, ///< a glyph of the SDF atlas
      };

      /**
       * One quad of BatchPipeline::Quad, Widget, DotGrid, PixelText or the live views (`struct
       * QuadInstance` in render2d.wgsl). quad_vertex adds the pixels of margin each kind needs for
       * its edges.
       */
      struct QuadInstance
      {
         float rect[4]; ///< x0, y0, x1, y1 on the canvas before the turn; a stroke's two ends
         /**
          * Shape: corner radius, stroke width (0 fills). Stroke: half width. Text: atlas uv rect.
          * DotGrid: spacing, dot radius, a dot's offset from the middle. PixelText: glyph index.
          * Live views: analyzer window.
          */
         float params[4];
         PackedColor color;
         uint16_t kind; ///< QuadKind or ShaderKind
         uint16_t turn; ///< rotation about the middle, in 1/65536 of a turn
      };
      static_assert(sizeof(QuadInstance) == 40);

      /** One straight piece of a cable (`struct CableInstance` in render2d.wgsl), for both passes. */
      struct CableSegment
      {
         float ends[4]; ///< the centre line's x, y at the start and at the end
         /** Unit offset to the strip's edge at each end: mitred to the neighbouring piece. */
         float normals[4];
         float along[2]; ///< distance from the cable's start at each end
         float shape[3]; ///< core half width, cable length, dash period or 0
         PackedColor color;
      };
      static_assert(sizeof(CableSegment) == 56);

      struct Vertex2D
      {
         float x, y;
         PackedColor color;
      };
      static_assert(sizeof(Vertex2D) == 12);

      struct BatchDrawCall
      {
         BatchPipeline pipeline = BatchPipeline::Quad;
         uint32_t first = 0; ///< in elements of the pipeline's stream
         uint32_t count = 0;
         bool hasScissor = false;
         float scissor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      };

      struct BatchFrameStats
      {
         uint32_t drawCalls = 0;
         uint32_t bytes = 0; ///< of the frame's buffer (frameUpload)
         uint32_t dropped = 0; ///< elements over a stream's ceiling (never written past the buffer)
      };

      class BatchedRenderer2D : public Renderer2D
      {
      public:
         /**
          * Hard ceilings per frame (40, 14 and 9 MB). Geometry past one is dropped and counted, never
          * uploaded past the GPU buffer; backends grow their buffer to fit a frame.
          */
         static constexpr uint32_t kMaxQuads = 1u << 20;
         static constexpr uint32_t kMaxCableSegments = 1u << 18;
         static constexpr uint32_t kMaxTriangleVertices = 3u << 18; // whole triangles: none is cut in half
         static constexpr uint32_t kInitialBufferBytes = 1u << 18;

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
         void snapText(bool snap) override { mSnapText = snap; }

         void drawQuad(ShaderKind kind, float x, float y, float w, float h) override;
         Color currentFillColor() const override { return mCurrentState.fillColor; }
         void drawDotGrid(float x, float y, float w, float h, float spacing, float originX, float originY,
                          float dotRadius) override;
         void drawCableStrip(const CableStrip& strip) override;

         void setDebugMode(WebGLDebugMode mode) override { mDebugMode = mode; }
         WebGLDebugMode getDebugMode() const override { return mDebugMode; }

         /** The last finished frame (or the one being built, before endFrame). */
         const BatchFrameStats& frameStats() const { return mStats; }
         const std::vector<QuadInstance>& frameQuads() const { return mQuads; }
         const std::vector<CableSegment>& frameCables() const { return mCables; }
         const std::vector<Vertex2D>& frameTriangles() const { return mTriangles; }
         const std::vector<BatchDrawCall>& frameDrawCalls() const { return mDrawCalls; }

         /** Smallest power-of-two buffer (at least kInitialBufferBytes) that holds `bytes`. */
         static uint32_t bufferCapacityFor(uint32_t bytes);

      protected:
         /** Whether this backend built `pipeline`. Quad, Widget and Solid always exist once it draws. */
         virtual bool hasPipeline(BatchPipeline pipeline) const = 0;
         /** Whether text() can use the SDF atlas for the current face. */
         virtual bool sdfTextAvailable() const = 0;
         /** Called from beginFrame before anything is recorded. */
         virtual void onBeginFrame() {}
         /** Upload the frame's streams and issue frameDrawCalls(); called from endFrame. */
         virtual void submitFrame() = 0;

         /** One quad under the current transform; `params` as QuadInstance describes them. */
         void pushQuad(BatchPipeline pipeline, uint16_t kind, float x0, float y0, float x1, float y1, const Color& color,
                       std::array<float, 4> params = {});

         /**
          * A stream of the finished frame as bytes, and where it goes in the frame's one buffer: at a
          * multiple of its element's size, so a shader can index the whole buffer as that stream.
          */
         struct StreamUpload
         {
            const void* data = nullptr;
            uint32_t bytes = 0;
            uint32_t offset = 0;
         };
         using FrameUpload = std::array<StreamUpload, static_cast<size_t>(VertexStream::Count)>;
         FrameUpload frameUpload() const;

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

         /** A path that is exactly one rect, rounded rect or circle (pre-transform), kept untessellated. */
         struct PendingShape
         {
            bool active = false;
            bool plain = false; ///< from rect(): filled with hard edges, stroked as four lines
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, r = 0.0f;
         };

         /** A point of the cable being built and its distance from the cable's start. */
         struct CableJoint
         {
            float x, y;
            float along;
         };

         void flushBatch();
         void addDrawCall(BatchPipeline pipeline, uint32_t first, uint32_t count);
         void setPipeline(BatchPipeline pipeline);
         uint32_t streamSize(VertexStream stream) const;
         void pushInstance(const QuadInstance& quad);
         void pushVertex(float x, float y, PackedColor color);
         void transformPoint(float& x, float& y) const;
         bool axisAligned() const { return mCurrentState.transform[1] == 0.0f && mCurrentState.transform[2] == 0.0f; }
         /** Turns the pending shape into path points (skewed transforms, debug modes, mixed paths). */
         void materializeShape();
         /** Fill or stroke the pending shape as one quad; false when it has to become a path. */
         bool drawPendingShape(bool strokeMode);
         void tessellateRoundedRect(float x, float y, float w, float h, float r);

         BatchPipeline mCurrentPipeline = BatchPipeline::Quad;
         std::vector<QuadInstance> mQuads;
         std::vector<CableSegment> mCables;
         std::vector<Vertex2D> mTriangles;
         std::vector<BatchDrawCall> mDrawCalls;
         uint32_t mBatchFirst = 0; ///< in the current pipeline's stream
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
         bool mSnapText = true;
         WebGLDebugMode mDebugMode = WebGLDebugMode::Normal;
      };

   } // namespace wasm
} // namespace bespoke
