/**
 * BespokeSynth WASM - Batched 2D renderer: state, paths, SDF shapes, quads and text
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/BatchedRenderer2D.h"
#include "BespokeWasm/PixelFont.h"
#include "BespokeWasm/SdfFont.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {

      namespace
      {
         constexpr int kArcTessellationFactor = 4;
         constexpr float PI = 3.14159265f;
         constexpr float TWO_PI = 6.28318530f;
         constexpr float HALF_PI = 1.57079632f;

         uint8_t toUnorm8(float v)
         {
            return static_cast<uint8_t>(std::max(0.0f, std::min(v, 1.0f)) * 255.0f + 0.5f);
         }

         uint16_t kindOf(ShaderKind kind)
         {
            return static_cast<uint16_t>(kind);
         }

         uint16_t kindOf(QuadKind kind)
         {
            return static_cast<uint16_t>(kind);
         }

         /** The x and y scale of a transform, and its rotation in 1/65536 of a turn. */
         struct Placement
         {
            float sx, sy;
            uint16_t turn;

            explicit Placement(const float* t)
            : sx(std::hypot(t[0], t[1]))
            , sy(std::hypot(t[2], t[3]))
            , turn(t[1] == 0.0f && t[2] == 0.0f
                   ? uint16_t{ 0 }
                   : static_cast<uint16_t>(static_cast<int32_t>(std::lround(std::atan2(t[1], t[0]) / TWO_PI * 65536.0f))))
            {
            }
         };
      } // namespace

      PackedColor::PackedColor(const Color& color)
      : r(toUnorm8(color.r))
      , g(toUnorm8(color.g))
      , b(toUnorm8(color.b))
      , a(toUnorm8(color.a))
      {
      }

      VertexStream batchPipelineStream(BatchPipeline pipeline)
      {
         switch (pipeline)
         {
            case BatchPipeline::Solid: return VertexStream::Triangles;
            case BatchPipeline::CableGlow:
            case BatchPipeline::CableCore: return VertexStream::Cables;
            default: return VertexStream::Quads;
         }
      }

      BatchPipeline batchPipelineFor(ShaderKind kind)
      {
         switch (kind)
         {
            case ShaderKind::Solid:
            case ShaderKind::SliderTrack:
            case ShaderKind::SliderFill:
            case ShaderKind::SliderHandle: return BatchPipeline::Quad;
            default: return BatchPipeline::Widget;
         }
      }

      uint32_t BatchedRenderer2D::bufferCapacityFor(uint32_t bytes)
      {
         uint32_t capacity = kInitialBufferBytes;
         while (capacity < bytes)
            capacity <<= 1;
         return capacity;
      }

      BatchedRenderer2D::BatchedRenderer2D()
      {
         reset();
      }

      void BatchedRenderer2D::beginFrame(int width, int height, float pixelRatio, float time)
      {
         mWidth = width;
         mHeight = height;
         mPixelRatio = pixelRatio > 0.0f ? pixelRatio : 1.0f;
         mTime = time;

         mQuads.clear();
         mCables.clear();
         mTriangles.clear();
         mDrawCalls.clear();
         mStateStack.clear();
         mBatchFirst = 0;
         mCurrentPipeline = BatchPipeline::Quad;
         mSnapText = true;
         mStats = {};
         beginPath();

         onBeginFrame();
         reset();
      }

      void BatchedRenderer2D::endFrame()
      {
         flushBatch();
         mStats.drawCalls = static_cast<uint32_t>(mDrawCalls.size());
         const StreamUpload last = frameUpload().back();
         mStats.bytes = last.offset + last.bytes;
         submitFrame();
      }

      BatchedRenderer2D::FrameUpload BatchedRenderer2D::frameUpload() const
      {
         FrameUpload upload{};
         uint32_t end = 0;
         const auto add = [&](VertexStream stream, const auto& elements)
         {
            const uint32_t size = sizeof(elements[0]);
            if (!elements.empty())
               end = (end + size - 1) / size * size;
            const uint32_t bytes = static_cast<uint32_t>(elements.size()) * size;
            upload[static_cast<size_t>(stream)] = { elements.data(), bytes, end };
            end += bytes;
         };
         add(VertexStream::Quads, mQuads);
         add(VertexStream::Cables, mCables);
         add(VertexStream::Triangles, mTriangles);
         return upload;
      }

      uint32_t BatchedRenderer2D::streamSize(VertexStream stream) const
      {
         switch (stream)
         {
            case VertexStream::Cables: return static_cast<uint32_t>(mCables.size());
            case VertexStream::Triangles: return static_cast<uint32_t>(mTriangles.size());
            default: return static_cast<uint32_t>(mQuads.size());
         }
      }

      void BatchedRenderer2D::flushBatch()
      {
         const uint32_t end = streamSize(batchPipelineStream(mCurrentPipeline));
         if (end > mBatchFirst)
         {
            const uint32_t count = end - mBatchFirst;
            addDrawCall(mCurrentPipeline, mBatchFirst, count);
            // Every cable of the batch glows under all of their cores.
            if (mCurrentPipeline == BatchPipeline::CableGlow)
               addDrawCall(BatchPipeline::CableCore, mBatchFirst, count);
         }
         mBatchFirst = end;
      }

      void BatchedRenderer2D::addDrawCall(BatchPipeline pipeline, uint32_t first, uint32_t count)
      {
         const bool hasScissor = mCurrentState.hasScissor;
         if (!mDrawCalls.empty())
         {
            // A clip or pipeline that was set and changed back with nothing drawn in between.
            BatchDrawCall& last = mDrawCalls.back();
            if (last.pipeline == pipeline && last.first + last.count == first && last.hasScissor == hasScissor &&
                (!hasScissor || std::memcmp(last.scissor, mCurrentState.scissor, sizeof(last.scissor)) == 0))
            {
               last.count += count;
               return;
            }
         }
         BatchDrawCall dc;
         dc.pipeline = pipeline;
         dc.first = first;
         dc.count = count;
         dc.hasScissor = hasScissor;
         if (hasScissor)
            std::memcpy(dc.scissor, mCurrentState.scissor, sizeof(dc.scissor));
         mDrawCalls.push_back(dc);
      }

      void BatchedRenderer2D::setPipeline(BatchPipeline pipeline)
      {
         if (mCurrentPipeline != pipeline)
         {
            flushBatch();
            mCurrentPipeline = pipeline;
            mBatchFirst = streamSize(batchPipelineStream(pipeline));
         }
      }

      void BatchedRenderer2D::pushInstance(const QuadInstance& quad)
      {
         if (mQuads.size() >= kMaxQuads)
            ++mStats.dropped;
         else
            mQuads.push_back(quad);
      }

      void BatchedRenderer2D::pushVertex(float x, float y, PackedColor color)
      {
         if (mTriangles.size() >= kMaxTriangleVertices)
            ++mStats.dropped;
         else
            mTriangles.push_back({ x, y, color });
      }

      void BatchedRenderer2D::transformPoint(float& x, float& y) const
      {
         const float* t = mCurrentState.transform;
         const float nx = t[0] * x + t[2] * y + t[4];
         const float ny = t[1] * x + t[3] * y + t[5];
         x = nx;
         y = ny;
      }

      // ---------------------------------------------------------------------------------------
      // State
      // ---------------------------------------------------------------------------------------

      void BatchedRenderer2D::save()
      {
         mStateStack.push_back(mCurrentState);
      }

      void BatchedRenderer2D::restore()
      {
         if (mStateStack.empty())
            return;
         const State previous = mStateStack.back();
         mStateStack.pop_back();
         if (previous.hasScissor != mCurrentState.hasScissor ||
             (previous.hasScissor && std::memcmp(previous.scissor, mCurrentState.scissor, sizeof(previous.scissor)) != 0))
            flushBatch();
         mCurrentState = previous;
      }

      void BatchedRenderer2D::reset()
      {
         if (mCurrentState.hasScissor)
            flushBatch();
         mCurrentState.transform[0] = 1.0f;
         mCurrentState.transform[1] = 0.0f;
         mCurrentState.transform[2] = 0.0f;
         mCurrentState.transform[3] = 1.0f;
         mCurrentState.transform[4] = 0.0f;
         mCurrentState.transform[5] = 0.0f;
         mCurrentState.fillColor = Color(1.0f, 1.0f, 1.0f, 1.0f);
         mCurrentState.strokeColor = Color(0.0f, 0.0f, 0.0f, 1.0f);
         mCurrentState.strokeWidth = 1.0f;
         mCurrentState.hasScissor = false;
      }

      void BatchedRenderer2D::translate(float x, float y)
      {
         // Post-multiply, so a translate after a scale moves in scaled units.
         float* t = mCurrentState.transform;
         t[4] += t[0] * x + t[2] * y;
         t[5] += t[1] * x + t[3] * y;
      }

      void BatchedRenderer2D::rotate(float angle)
      {
         const float cs = cosf(angle);
         const float sn = sinf(angle);
         float t[6];
         std::memcpy(t, mCurrentState.transform, sizeof(t));
         mCurrentState.transform[0] = t[0] * cs + t[2] * sn;
         mCurrentState.transform[1] = t[1] * cs + t[3] * sn;
         mCurrentState.transform[2] = -t[0] * sn + t[2] * cs;
         mCurrentState.transform[3] = -t[1] * sn + t[3] * cs;
      }

      void BatchedRenderer2D::scale(float x, float y)
      {
         mCurrentState.transform[0] *= x;
         mCurrentState.transform[1] *= x;
         mCurrentState.transform[2] *= y;
         mCurrentState.transform[3] *= y;
      }

      void BatchedRenderer2D::resetTransform()
      {
         mCurrentState.transform[0] = 1.0f;
         mCurrentState.transform[1] = 0.0f;
         mCurrentState.transform[2] = 0.0f;
         mCurrentState.transform[3] = 1.0f;
         mCurrentState.transform[4] = 0.0f;
         mCurrentState.transform[5] = 0.0f;
      }

      void BatchedRenderer2D::scissor(float x, float y, float w, float h)
      {
         const bool same = mCurrentState.hasScissor && mCurrentState.scissor[0] == x && mCurrentState.scissor[1] == y &&
                           mCurrentState.scissor[2] == w && mCurrentState.scissor[3] == h;
         if (same)
            return;
         // Geometry recorded so far belongs to the previous clip.
         flushBatch();
         mCurrentState.scissor[0] = x;
         mCurrentState.scissor[1] = y;
         mCurrentState.scissor[2] = w;
         mCurrentState.scissor[3] = h;
         mCurrentState.hasScissor = true;
      }

      void BatchedRenderer2D::resetScissor()
      {
         if (!mCurrentState.hasScissor)
            return;
         flushBatch();
         mCurrentState.hasScissor = false;
      }

      void BatchedRenderer2D::fillColor(const Color& color)
      {
         mCurrentState.fillColor = color;
      }

      void BatchedRenderer2D::strokeColor(const Color& color)
      {
         mCurrentState.strokeColor = color;
      }

      void BatchedRenderer2D::strokeWidth(float width)
      {
         mCurrentState.strokeWidth = width;
      }

      // ---------------------------------------------------------------------------------------
      // Paths
      // ---------------------------------------------------------------------------------------

      void BatchedRenderer2D::beginPath()
      {
         mPathPoints.clear();
         mPathHasStart = false;
         mPendingShape.active = false;
      }

      void BatchedRenderer2D::moveTo(float x, float y)
      {
         materializeShape();
         transformPoint(x, y);
         mPathStartX = x;
         mPathStartY = y;
         mPathX = x;
         mPathY = y;
         mPathHasStart = true;
      }

      void BatchedRenderer2D::lineTo(float x, float y)
      {
         materializeShape();
         transformPoint(x, y);
         if (mPathHasStart)
         {
            mPathPoints.push_back(mPathX);
            mPathPoints.push_back(mPathY);
            mPathPoints.push_back(x);
            mPathPoints.push_back(y);
         }
         mPathX = x;
         mPathY = y;
      }

      void BatchedRenderer2D::closePath()
      {
         if (mPendingShape.active)
            return; // a pending shape is closed by construction
         if (!mPathHasStart)
            return;
         // lineTo would transform the already-transformed start point again.
         mPathPoints.push_back(mPathX);
         mPathPoints.push_back(mPathY);
         mPathPoints.push_back(mPathStartX);
         mPathPoints.push_back(mPathStartY);
         mPathX = mPathStartX;
         mPathY = mPathStartY;
      }

      void BatchedRenderer2D::bezierTo(float c1x, float c1y, float c2x, float c2y, float x, float y)
      {
         materializeShape();
         const int segments = 20;
         const float px = mPathX;
         const float py = mPathY;
         transformPoint(c1x, c1y);
         transformPoint(c2x, c2y);
         transformPoint(x, y);

         for (int i = 1; i <= segments; ++i)
         {
            const float t = static_cast<float>(i) / segments;
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float mt = 1.0f - t;
            const float mt2 = mt * mt;
            const float mt3 = mt2 * mt;

            const float bx = mt3 * px + 3.0f * mt2 * t * c1x + 3.0f * mt * t2 * c2x + t3 * x;
            const float by = mt3 * py + 3.0f * mt2 * t * c1y + 3.0f * mt * t2 * c2y + t3 * y;

            mPathPoints.push_back(mPathX);
            mPathPoints.push_back(mPathY);
            mPathPoints.push_back(bx);
            mPathPoints.push_back(by);
            mPathX = bx;
            mPathY = by;
         }
      }

      void BatchedRenderer2D::quadTo(float cx, float cy, float x, float y)
      {
         // mPathX/Y are transformed; convert the control point through the same space.
         materializeShape();
         const float* t = mCurrentState.transform;
         const float det = t[0] * t[3] - t[1] * t[2];
         float startX = mPathX;
         float startY = mPathY;
         if (std::fabs(det) > 1e-12f)
         {
            const float dx = mPathX - t[4];
            const float dy = mPathY - t[5];
            startX = (t[3] * dx - t[2] * dy) / det;
            startY = (-t[1] * dx + t[0] * dy) / det;
         }
         const float c1x = startX + (2.0f / 3.0f) * (cx - startX);
         const float c1y = startY + (2.0f / 3.0f) * (cy - startY);
         const float c2x = x + (2.0f / 3.0f) * (cx - x);
         const float c2y = y + (2.0f / 3.0f) * (cy - y);
         bezierTo(c1x, c1y, c2x, c2y, x, y);
      }

      void BatchedRenderer2D::arc(float cx, float cy, float r, float a0, float a1, int dir)
      {
         materializeShape();
         float da = a1 - a0;
         // dir=0 is the natural sweep from a0 to a1 (quarter turns, full circles); only a wrapped
         // clockwise sweep is normalized.
         if (dir == 1 && da < 0)
            da += TWO_PI;

         // Points are computed in local space so the radius follows the transform's scale.
         const int numSegments = std::max(3, static_cast<int>(std::abs(da) * r / kArcTessellationFactor));
         const float dAngle = da / static_cast<float>(numSegments);

         if (!mPathHasStart)
            moveTo(cx + cosf(a0) * r, cy + sinf(a0) * r);

         for (int i = 1; i <= numSegments; ++i)
         {
            const float angle = a0 + dAngle * static_cast<float>(i);
            float x = cx + cosf(angle) * r;
            float y = cy + sinf(angle) * r;
            transformPoint(x, y);
            mPathPoints.push_back(mPathX);
            mPathPoints.push_back(mPathY);
            mPathPoints.push_back(x);
            mPathPoints.push_back(y);
            mPathX = x;
            mPathY = y;
         }
      }

      void BatchedRenderer2D::arcTo(float x1, float y1, float x2, float y2, float radius)
      {
         (void)radius;
         lineTo(x1, y1);
         lineTo(x2, y2);
      }

      void BatchedRenderer2D::rect(float x, float y, float w, float h)
      {
         if (mDebugMode == WebGLDebugMode::SimplifiedModules)
         {
            drawQuad(ShaderKind::Solid, x, y, w, h);
            return;
         }
         beginPath();
         mPendingShape = { true, true, x, y, w, h, 0.0f };
      }

      void BatchedRenderer2D::tessellateRoundedRect(float x, float y, float w, float h, float r)
      {
         r = std::min(r, std::min(w, h) * 0.5f);
         moveTo(x + r, y);
         lineTo(x + w - r, y);
         arc(x + w - r, y + r, r, -HALF_PI, 0.0f, 0);
         lineTo(x + w, y + h - r);
         arc(x + w - r, y + h - r, r, 0.0f, HALF_PI, 0);
         lineTo(x + r, y + h);
         arc(x + r, y + h - r, r, HALF_PI, PI, 0);
         lineTo(x, y + r);
         arc(x + r, y + r, r, PI, PI * 1.5f, 0);
         closePath();
      }

      void BatchedRenderer2D::roundedRect(float x, float y, float w, float h, float r)
      {
         if (mDebugMode == WebGLDebugMode::SimplifiedModules)
         {
            drawQuad(ShaderKind::Solid, x, y, w, h);
            return;
         }
         beginPath();
         if (!(w > 0.0f) || !(h > 0.0f))
            return;
         mPendingShape = { true, false, x, y, w, h, std::max(0.0f, std::min(r, std::min(w, h) * 0.5f)) };
      }

      void BatchedRenderer2D::circle(float cx, float cy, float r)
      {
         beginPath();
         if (!(r > 0.0f))
            return;
         mPendingShape = { true, false, cx - r, cy - r, r * 2.0f, r * 2.0f, r };
      }

      void BatchedRenderer2D::materializeShape()
      {
         if (!mPendingShape.active)
            return;
         const PendingShape shape = mPendingShape;
         mPendingShape.active = false;
         if (shape.plain)
         {
            moveTo(shape.x, shape.y);
            lineTo(shape.x + shape.w, shape.y);
            lineTo(shape.x + shape.w, shape.y + shape.h);
            lineTo(shape.x, shape.y + shape.h);
            closePath();
            return;
         }
         if (shape.w == shape.h && shape.r * 2.0f >= shape.w)
         {
            const float r = shape.r;
            arc(shape.x + r, shape.y + r, r, 0.0f, TWO_PI, 0);
            closePath();
            return;
         }
         tessellateRoundedRect(shape.x, shape.y, shape.w, shape.h, shape.r);
      }

      bool BatchedRenderer2D::drawPendingShape(bool strokeMode)
      {
         // A quad cannot be skewed, and wireframe mode shows the triangles.
         const float* t = mCurrentState.transform;
         const float across = std::fabs(t[0] * t[2] + t[1] * t[3]);
         if (across > 1e-4f * std::fabs(t[0] * t[3] - t[1] * t[2]) || mDebugMode == WebGLDebugMode::Wireframe)
            return false;

         const PendingShape& s = mPendingShape;
         if (s.plain)
         {
            if (strokeMode)
               return false; // four lines, as every other path
            pushQuad(BatchPipeline::Quad, kindOf(QuadKind::Solid), s.x, s.y, s.x + s.w, s.y + s.h, mCurrentState.fillColor);
            return true;
         }
         const Placement placement(t);
         const float radius = std::min(s.r * std::min(placement.sx, placement.sy),
                                       std::min(s.w * placement.sx, s.h * placement.sy) * 0.5f);
         // Strokes stay at least a pixel wide, as those of a path do.
         const float lineWidth = strokeMode ? std::max(1.0f, mCurrentState.strokeWidth) : 0.0f;
         pushQuad(BatchPipeline::Quad, kindOf(QuadKind::Shape), s.x, s.y, s.x + s.w, s.y + s.h,
                  strokeMode ? mCurrentState.strokeColor : mCurrentState.fillColor, { radius, lineWidth });
         return true;
      }

      void BatchedRenderer2D::fill()
      {
         if (mPendingShape.active)
         {
            if (drawPendingShape(false))
               return;
            materializeShape();
         }

         setPipeline(BatchPipeline::Solid);
         if (mPathPoints.size() < 4)
            return;

         float cx = 0.0f;
         float cy = 0.0f;
         int numPoints = 0;
         for (size_t i = 0; i < mPathPoints.size(); i += 2)
         {
            cx += mPathPoints[i];
            cy += mPathPoints[i + 1];
            ++numPoints;
         }
         cx /= static_cast<float>(numPoints);
         cy /= static_cast<float>(numPoints);

         // Path points are stored as segments (x1, y1, x2, y2): one fan triangle per segment.
         const PackedColor color(mCurrentState.fillColor);
         for (size_t i = 0; i + 3 < mPathPoints.size(); i += 4)
         {
            pushVertex(cx, cy, color);
            pushVertex(mPathPoints[i], mPathPoints[i + 1], color);
            pushVertex(mPathPoints[i + 2], mPathPoints[i + 3], color);
         }
      }

      void BatchedRenderer2D::stroke()
      {
         if (mPendingShape.active)
         {
            if (drawPendingShape(true))
               return;
            materializeShape();
         }

         // One quad per piece, its edges anti-aliased in the shader (4x MSAA cost more, see
         // docs/wasm/gpu-testing.md#anti-aliasing). Wireframe debug keeps hard 1px lines.
         const bool wireframe = mDebugMode == WebGLDebugMode::Wireframe;
         setPipeline(wireframe ? BatchPipeline::Solid : BatchPipeline::Quad);
         const float halfWidth = wireframe ? 0.5f : std::max(1.0f, mCurrentState.strokeWidth) * 0.5f;
         const PackedColor color(mCurrentState.strokeColor);
         for (size_t i = 0; i + 3 < mPathPoints.size(); i += 4)
         {
            const float x1 = mPathPoints[i];
            const float y1 = mPathPoints[i + 1];
            const float x2 = mPathPoints[i + 2];
            const float y2 = mPathPoints[i + 3];

            const float dx = x2 - x1;
            const float dy = y2 - y1;
            const float len = sqrtf(dx * dx + dy * dy);
            if (len < 0.0001f)
               continue;

            if (!wireframe)
            {
               pushInstance({ { x1, y1, x2, y2 }, { halfWidth, 0.0f, 0.0f, 0.0f }, color, kindOf(QuadKind::Stroke), 0 });
               continue;
            }
            const float nx = -dy / len * halfWidth;
            const float ny = dx / len * halfWidth;
            pushVertex(x1 - nx, y1 - ny, color);
            pushVertex(x1 + nx, y1 + ny, color);
            pushVertex(x2 + nx, y2 + ny, color);
            pushVertex(x1 - nx, y1 - ny, color);
            pushVertex(x2 + nx, y2 + ny, color);
            pushVertex(x2 - nx, y2 - ny, color);
         }
      }

      void BatchedRenderer2D::ellipse(float cx, float cy, float rx, float ry)
      {
         beginPath();
         const int segments = 32;
         for (int i = 0; i <= segments; ++i)
         {
            const float angle = (static_cast<float>(i) / segments) * TWO_PI;
            const float x = cx + cosf(angle) * rx;
            const float y = cy + sinf(angle) * ry;
            if (i == 0)
               moveTo(x, y);
            else
               lineTo(x, y);
         }
         closePath();
      }

      void BatchedRenderer2D::line(float x1, float y1, float x2, float y2)
      {
         beginPath();
         moveTo(x1, y1);
         lineTo(x2, y2);
         stroke();
      }

      // ---------------------------------------------------------------------------------------
      // Text
      // ---------------------------------------------------------------------------------------

      void BatchedRenderer2D::fontSize(float size)
      {
         mFontSize = size;
      }

      void BatchedRenderer2D::fontFace(const char* name)
      {
         mFontName = name ? name : "";
      }

      void BatchedRenderer2D::text(float x, float y, const char* string)
      {
         if (!string || string[0] == '\0')
            return;

         const Color textColor = mCurrentState.fillColor;
         if (sdfTextAvailable())
         {
            const float* t = mCurrentState.transform;
            if (mSnapText && axisAligned() && t[3] != 0.0f)
            {
               const float baseline = t[3] * y + t[5];
               y += (std::round(baseline * mPixelRatio) / mPixelRatio - baseline) / t[3];
            }
            uiSdfFont().layout(string, x, y, mFontSize, [&](const SdfGlyphQuad& q)
                               {
                                  pushQuad(BatchPipeline::Quad, kindOf(QuadKind::Text), q.x0, q.y0, q.x1, q.y1, textColor,
                                           { q.u0, q.v0, q.u1, q.v1 });
                               });
            return;
         }
         if (!hasPipeline(BatchPipeline::PixelText))
            return;

         const float charHeight = mFontSize;
         const float charSpacing = mFontSize * kPixelFontCharSpacingRatio;
         float currentX = x;
         const size_t len = strlen(string);
         for (size_t i = 0; i < len;)
         {
            const PixelFontGlyph glyph = pixelFontDecodeGlyph(string, i, len);
            if (glyph.byteLength == 0)
               break;
            i += glyph.byteLength;

            const float charWidth = pixelFontGlyphAdvance(glyph.index, mFontSize);
            if (glyph.index != 0)
            {
               const float x1 = currentX;
               const float y1 = y - charHeight * kPixelFontBaselineRatio;
               pushQuad(BatchPipeline::PixelText, 0, x1, y1, x1 + charWidth, y1 + charHeight, textColor,
                        { static_cast<float>(glyph.index) });
            }
            currentX += charWidth + charSpacing;
         }
      }

      float BatchedRenderer2D::textWidth(const char* string)
      {
         if (sdfTextAvailable())
            return uiSdfFont().textWidth(string, mFontSize);
         return pixelFontTextWidth(string, mFontSize);
      }

      float BatchedRenderer2D::textHeight() const
      {
         return pixelFontTextHeight(mFontSize);
      }

      // ---------------------------------------------------------------------------------------
      // Shader quads
      // ---------------------------------------------------------------------------------------

      void BatchedRenderer2D::pushQuad(BatchPipeline pipeline, uint16_t kind, float x0, float y0, float x1, float y1,
                                       const Color& color, std::array<float, 4> params)
      {
         setPipeline(pipeline);
         QuadInstance quad;
         quad.color = PackedColor(color);
         quad.kind = kind;
         std::copy(params.begin(), params.end(), quad.params);
         if (axisAligned())
         {
            transformPoint(x0, y0);
            transformPoint(x1, y1);
            quad.turn = 0;
         }
         else
         {
            // The quad before the turn, around the middle it is turned about.
            const Placement placement(mCurrentState.transform);
            float cx = (x0 + x1) * 0.5f;
            float cy = (y0 + y1) * 0.5f;
            const float hw = (x1 - x0) * 0.5f * placement.sx;
            const float hh = (y1 - y0) * 0.5f * placement.sy;
            transformPoint(cx, cy);
            x0 = cx - hw;
            x1 = cx + hw;
            y0 = cy - hh;
            y1 = cy + hh;
            quad.turn = placement.turn;
         }
         quad.rect[0] = std::min(x0, x1);
         quad.rect[1] = std::min(y0, y1);
         quad.rect[2] = std::max(x0, x1);
         quad.rect[3] = std::max(y0, y1);
         pushInstance(quad);
      }

      void BatchedRenderer2D::drawQuad(ShaderKind kind, float x, float y, float w, float h)
      {
         const Color& color = mCurrentState.fillColor;
         const bool plain = kind == ShaderKind::Solid || kind >= ShaderKind::Count || mDebugMode == WebGLDebugMode::Wireframe;
         if (!plain && (!(w > 0.0f) || !(h > 0.0f)))
            return;
         if (plain)
            kind = ShaderKind::Solid;
         pushQuad(batchPipelineFor(kind), kindOf(kind), x, y, x + w, y + h, color);
      }

      void BatchedRenderer2D::drawCableStrip(const CableStrip& strip)
      {
         if (!hasPipeline(BatchPipeline::CableCore) || mDebugMode == WebGLDebugMode::Wireframe)
         {
            Renderer2D::drawCableStrip(strip);
            return;
         }

         // Zero-length pieces have no direction; what is left has one per joint.
         mCableJoints.clear();
         float length = 0.0f;
         for (int i = 0; i < strip.count; ++i)
         {
            float x = strip.points[i * 2];
            float y = strip.points[i * 2 + 1];
            transformPoint(x, y);
            if (!mCableJoints.empty())
            {
               const float step = std::hypot(x - mCableJoints.back().x, y - mCableJoints.back().y);
               if (!(step > 1e-3f))
                  continue;
               length += step;
            }
            mCableJoints.push_back({ x, y, length });
         }
         const int count = static_cast<int>(mCableJoints.size());
         if (count < 2)
            return;

         const float* t = mCurrentState.transform;
         const float halfWidth = strip.halfWidth * std::sqrt(std::fabs(t[0] * t[3] - t[1] * t[2]));
         // Whole dashes only, so both ends of the cable are drawn.
         const float period = strip.dashPeriod > 0.0f ? length / std::max(1.0f, std::round(length / strip.dashPeriod)) : 0.0f;
         const PackedColor color(strip.color);
         setPipeline(BatchPipeline::CableGlow);

         // The offset from the centre line to the strip's edge at a joint, for the piece on one side.
         const auto normal = [&](int piece, float& nx, float& ny)
         {
            const CableJoint& a = mCableJoints[static_cast<size_t>(piece)];
            const CableJoint& b = mCableJoints[static_cast<size_t>(piece) + 1];
            const float inv = 1.0f / (b.along - a.along);
            nx = -(b.y - a.y) * inv;
            ny = (b.x - a.x) * inv;
         };
         const auto mitre = [&](int joint, int piece, float& nx, float& ny)
         {
            normal(piece, nx, ny);
            const int other = joint == piece ? piece - 1 : piece + 1;
            if (other < 0 || other >= count - 1)
               return;
            float ox = 0.0f, oy = 0.0f;
            normal(other, ox, oy);
            const float cosine = nx * ox + ny * oy;
            if (cosine < -0.1f)
               return; // a cusp: butt the pieces together rather than shoot out a spike
            // The mitre points along n1 + n2; scaled so it is one half width away from both pieces.
            const float scale = 1.0f / (1.0f + cosine);
            nx = (nx + ox) * scale;
            ny = (ny + oy) * scale;
         };

         for (int piece = 0; piece + 1 < count; ++piece)
         {
            if (mCables.size() >= kMaxCableSegments)
            {
               ++mStats.dropped;
               continue;
            }
            const CableJoint& a = mCableJoints[static_cast<size_t>(piece)];
            const CableJoint& b = mCableJoints[static_cast<size_t>(piece) + 1];
            CableSegment segment{ { a.x, a.y, b.x, b.y }, {}, { a.along, b.along }, { halfWidth, length, period }, color };
            mitre(piece, piece, segment.normals[0], segment.normals[1]);
            mitre(piece + 1, piece, segment.normals[2], segment.normals[3]);
            mCables.push_back(segment);
         }
      }

      void BatchedRenderer2D::drawDotGrid(float x, float y, float w, float h, float spacing, float originX,
                                          float originY, float dotRadius)
      {
         const float* t = mCurrentState.transform;
         if (!hasPipeline(BatchPipeline::DotGrid) || !axisAligned() || std::fabs(t[0]) != std::fabs(t[3]))
         {
            Renderer2D::drawDotGrid(x, y, w, h, spacing, originX, originY, dotRadius);
            return;
         }
         if (!(spacing > 0.0f) || !(w > 0.0f) || !(h > 0.0f))
            return;
         // The dot nearest the quad's middle, so the shader counts cells from small numbers.
         const float middleX = x + w * 0.5f;
         const float middleY = y + h * 0.5f;
         const float dotX = originX + std::round((middleX - originX) / spacing) * spacing;
         const float dotY = originY + std::round((middleY - originY) / spacing) * spacing;
         const float scale = std::fabs(t[0]);
         pushQuad(BatchPipeline::DotGrid, 0, x, y, x + w, y + h, mCurrentState.fillColor,
                  { spacing * scale, dotRadius * scale, (dotX - middleX) * t[0], (dotY - middleY) * t[3] });
      }

   } // namespace wasm
} // namespace bespoke
