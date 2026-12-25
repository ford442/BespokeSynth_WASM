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

         constexpr std::array<BatchPipeline, static_cast<size_t>(ShaderKind::Count)> kShaderPipelines = {
            BatchPipeline::Solid,
            BatchPipeline::KnobHighlight,
            BatchPipeline::DialTicks,
            BatchPipeline::SliderTrack,
            BatchPipeline::SliderFill,
            BatchPipeline::SliderHandle,
            BatchPipeline::Button,
            BatchPipeline::ButtonHover,
            BatchPipeline::ToggleSwitch,
            BatchPipeline::ToggleThumb,
            BatchPipeline::VUMeter,
            BatchPipeline::ADSRGrid,
            BatchPipeline::PanelBackground,
            BatchPipeline::PanelBordered,
            BatchPipeline::LEDOn,
            BatchPipeline::LEDOff,
            BatchPipeline::SpectrumBar,
            BatchPipeline::SpectrumPeak,
            BatchPipeline::ProgressBar,
            BatchPipeline::ModWheel,
            BatchPipeline::ScopeGrid,
            BatchPipeline::FaderGroove,
            BatchPipeline::FaderCap,
         };
      } // namespace

      BatchPipeline batchPipelineFor(ShaderKind kind)
      {
         const size_t index = static_cast<size_t>(kind);
         return index < kShaderPipelines.size() ? kShaderPipelines[index] : BatchPipeline::Solid;
      }

      uint32_t BatchedRenderer2D::bufferCapacityFor(uint32_t vertices)
      {
         uint32_t capacity = kInitialBufferVertices;
         while (capacity < vertices && capacity < kMaxFrameVertices)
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

         mVertices.clear();
         mDrawCalls.clear();
         mStateStack.clear();
         mCurrentBatchFirstVertex = 0;
         mCurrentPipeline = BatchPipeline::Solid;
         mStats = {};
         beginPath();

         onBeginFrame();
         reset();
      }

      void BatchedRenderer2D::endFrame()
      {
         flushBatch();
         // A batch cut at the vertex ceiling may end in a partial triangle.
         if (!mDrawCalls.empty())
         {
            BatchDrawCall& last = mDrawCalls.back();
            last.vertexCount -= last.vertexCount % 3;
         }
         mStats.vertices = static_cast<uint32_t>(mVertices.size());
         mStats.drawCalls = static_cast<uint32_t>(mDrawCalls.size());
         submitFrame();
      }

      void BatchedRenderer2D::flushBatch()
      {
         const uint32_t batchCount = static_cast<uint32_t>(mVertices.size()) - mCurrentBatchFirstVertex;
         if (batchCount > 0)
         {
            BatchDrawCall dc;
            dc.pipeline = mCurrentPipeline;
            dc.firstVertex = mCurrentBatchFirstVertex;
            dc.vertexCount = batchCount;
            dc.hasScissor = mCurrentState.hasScissor;
            if (dc.hasScissor)
               std::memcpy(dc.scissor, mCurrentState.scissor, sizeof(dc.scissor));
            mDrawCalls.push_back(dc);
         }
         mCurrentBatchFirstVertex = static_cast<uint32_t>(mVertices.size());
      }

      void BatchedRenderer2D::setPipeline(BatchPipeline pipeline)
      {
         if (mCurrentPipeline != pipeline)
         {
            flushBatch();
            mCurrentPipeline = pipeline;
         }
      }

      void BatchedRenderer2D::pushVertex(float x, float y, float u, float v, const Color& color, const float* shape)
      {
         if (mVertices.size() >= kMaxFrameVertices)
         {
            ++mStats.droppedVertices;
            return;
         }
         Vertex2D vtx;
         vtx.x = x;
         vtx.y = y;
         vtx.u = u;
         vtx.v = v;
         vtx.color = color;
         if (shape)
            std::memcpy(vtx.shape, shape, sizeof(vtx.shape));
         mVertices.push_back(vtx);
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
            drawSolidQuad(x, y, w, h, mCurrentState.fillColor);
            return;
         }
         beginPath();
         moveTo(x, y);
         lineTo(x + w, y);
         lineTo(x + w, y + h);
         lineTo(x, y + h);
         closePath();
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
            drawSolidQuad(x, y, w, h, mCurrentState.fillColor);
            return;
         }
         beginPath();
         if (!(w > 0.0f) || !(h > 0.0f))
            return;
         mPendingShape.active = true;
         mPendingShape.x = x;
         mPendingShape.y = y;
         mPendingShape.w = w;
         mPendingShape.h = h;
         mPendingShape.r = std::max(0.0f, std::min(r, std::min(w, h) * 0.5f));
      }

      void BatchedRenderer2D::circle(float cx, float cy, float r)
      {
         beginPath();
         if (!(r > 0.0f))
            return;
         mPendingShape.active = true;
         mPendingShape.x = cx - r;
         mPendingShape.y = cy - r;
         mPendingShape.w = r * 2.0f;
         mPendingShape.h = r * 2.0f;
         mPendingShape.r = r;
      }

      void BatchedRenderer2D::materializeShape()
      {
         if (!mPendingShape.active)
            return;
         const PendingShape shape = mPendingShape;
         mPendingShape.active = false;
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
         const float* t = mCurrentState.transform;
         // The SDF quad is axis-aligned; rotated or skewed shapes are tessellated.
         if (!hasPipeline(BatchPipeline::SdfShape) || t[1] != 0.0f || t[2] != 0.0f ||
             mDebugMode == WebGLDebugMode::Wireframe)
            return false;

         const float sx = std::fabs(t[0]);
         const float sy = std::fabs(t[3]);
         float cx = mPendingShape.x + mPendingShape.w * 0.5f;
         float cy = mPendingShape.y + mPendingShape.h * 0.5f;
         transformPoint(cx, cy);
         const float hw = mPendingShape.w * 0.5f * sx;
         const float hh = mPendingShape.h * 0.5f * sy;
         const float radius = std::min(mPendingShape.r * std::min(sx, sy), std::min(hw, hh));
         // Strokes stay at least a pixel wide, as the tessellated path does.
         const float lineWidth = strokeMode ? std::max(1.0f, mCurrentState.strokeWidth) : 0.0f;
         const float margin = lineWidth * 0.5f + 1.5f;
         const float shape[4] = { hw, hh, radius, lineWidth };
         const Color& color = strokeMode ? mCurrentState.strokeColor : mCurrentState.fillColor;

         setPipeline(BatchPipeline::SdfShape);
         const float x0 = cx - hw - margin;
         const float y0 = cy - hh - margin;
         const float x1 = cx + hw + margin;
         const float y1 = cy + hh + margin;
         // uv is the offset from the shape's center in px.
         const float u0 = -hw - margin;
         const float v0 = -hh - margin;
         const float u1 = hw + margin;
         const float v1 = hh + margin;
         pushVertex(x0, y0, u0, v0, color, shape);
         pushVertex(x1, y0, u1, v0, color, shape);
         pushVertex(x1, y1, u1, v1, color, shape);
         pushVertex(x0, y0, u0, v0, color, shape);
         pushVertex(x1, y1, u1, v1, color, shape);
         pushVertex(x0, y1, u0, v1, color, shape);
         ++mStats.sdfShapes;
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
         for (size_t i = 0; i + 3 < mPathPoints.size(); i += 4)
         {
            pushVertex(cx, cy, 0.0f, 0.0f, mCurrentState.fillColor);
            pushVertex(mPathPoints[i], mPathPoints[i + 1], 0.0f, 0.0f, mCurrentState.fillColor);
            pushVertex(mPathPoints[i + 2], mPathPoints[i + 3], 0.0f, 0.0f, mCurrentState.fillColor);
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

         // Analytic edge coverage (fs_aa_stroke) on a quad widened by a 1px fringe; it is the
         // anti-aliasing for strokes on both backends (4x MSAA cost more, see
         // docs/wasm/gpu-testing.md#anti-aliasing). Wireframe debug keeps hard 1px lines.
         const bool analytic = hasPipeline(BatchPipeline::AaStroke) && mDebugMode != WebGLDebugMode::Wireframe;
         setPipeline(analytic ? BatchPipeline::AaStroke : BatchPipeline::Solid);
         float w = mCurrentState.strokeWidth;
         if (w < 1.0f || mDebugMode == WebGLDebugMode::Wireframe)
            w = 1.0f;
         const float halfWidth = w * 0.5f;
         const float extent = analytic ? halfWidth + 1.0f : halfWidth;
         const float shape[4] = { halfWidth, 0.0f, 0.0f, 0.0f };
         const Color& c = mCurrentState.strokeColor;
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

            // v is the offset from the centre line in px.
            const float nx = -dy / len * extent;
            const float ny = dx / len * extent;
            pushVertex(x1 - nx, y1 - ny, 0.0f, -extent, c, shape);
            pushVertex(x1 + nx, y1 + ny, 0.0f, extent, c, shape);
            pushVertex(x2 + nx, y2 + ny, 0.0f, extent, c, shape);
            pushVertex(x1 - nx, y1 - ny, 0.0f, -extent, c, shape);
            pushVertex(x2 + nx, y2 + ny, 0.0f, extent, c, shape);
            pushVertex(x2 - nx, y2 - ny, 0.0f, -extent, c, shape);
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
         if (sdfTextAvailable() && hasPipeline(BatchPipeline::SdfText))
         {
            uiSdfFont().layout(string, x, y, mFontSize, [&](const SdfGlyphQuad& q)
                               {
                                  pushQuad(BatchPipeline::SdfText, q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1,
                                           textColor);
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
               const float u0 = static_cast<float>(glyph.index);
               const float x1 = currentX;
               const float y1 = y - charHeight * kPixelFontBaselineRatio;
               pushQuad(BatchPipeline::PixelText, x1, y1, x1 + charWidth, y1 + charHeight, u0, 0.0f, u0 + 1.0f, 1.0f,
                        textColor);
            }
            currentX += charWidth + charSpacing;
         }
      }

      float BatchedRenderer2D::textWidth(const char* string)
      {
         if (sdfTextAvailable() && hasPipeline(BatchPipeline::SdfText))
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

      void BatchedRenderer2D::pushQuad(BatchPipeline pipeline, float x0, float y0, float x1, float y1, float u0,
                                       float v0, float u1, float v1, const Color& color, const float* shape)
      {
         setPipeline(pipeline);
         float tx1 = x0, ty1 = y0;
         float tx2 = x1, ty2 = y0;
         float tx3 = x1, ty3 = y1;
         float tx4 = x0, ty4 = y1;
         transformPoint(tx1, ty1);
         transformPoint(tx2, ty2);
         transformPoint(tx3, ty3);
         transformPoint(tx4, ty4);
         pushVertex(tx1, ty1, u0, v0, color, shape);
         pushVertex(tx2, ty2, u1, v0, color, shape);
         pushVertex(tx3, ty3, u1, v1, color, shape);
         pushVertex(tx1, ty1, u0, v0, color, shape);
         pushVertex(tx3, ty3, u1, v1, color, shape);
         pushVertex(tx4, ty4, u0, v1, color, shape);
      }

      void BatchedRenderer2D::drawQuad(ShaderKind kind, float x, float y, float w, float h)
      {
         const BatchPipeline pipeline = batchPipelineFor(kind);
         const float* t = mCurrentState.transform;
         const float scaleX = std::hypot(t[0], t[1]);
         const float scaleY = std::hypot(t[2], t[3]);
         if (pipeline == BatchPipeline::Solid || !hasPipeline(pipeline) || mDebugMode == WebGLDebugMode::Wireframe)
         {
            drawSolidQuad(x, y, w, h, mCurrentState.fillColor);
            return;
         }
         if (!(w * scaleX > 0.0f) || !(h * scaleY > 0.0f))
            return;
         // A pixel of room on each side: the shader covers the pixels the widget's edges touch.
         const float marginX = 1.0f / scaleX;
         const float marginY = 1.0f / scaleY;
         const float shape[4] = { w * scaleX, h * scaleY, 0.0f, 0.0f };
         pushQuad(pipeline, x - marginX, y - marginY, x + w + marginX, y + h + marginY, -marginX / w, -marginY / h,
                  1.0f + marginX / w, 1.0f + marginY / h, mCurrentState.fillColor, shape);
      }

      void BatchedRenderer2D::drawCableStrip(CablePass pass, const CableStrip& strip)
      {
         const BatchPipeline pipeline = pass == CablePass::Glow ? BatchPipeline::CableGlow : BatchPipeline::CableCore;
         if (!hasPipeline(pipeline) || mDebugMode == WebGLDebugMode::Wireframe)
         {
            Renderer2D::drawCableStrip(pass, strip);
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
         // fs_cable_glow fades out over 3 core widths; both passes leave room for the edge ramp.
         const float extent = halfWidth * (pass == CablePass::Glow ? 3.0f : 1.0f) + 1.5f;
         // Whole dashes only, so both ends of the cable are drawn.
         const float period = strip.dashPeriod > 0.0f ? length / std::max(1.0f, std::round(length / strip.dashPeriod)) : 0.0f;
         const float shape[4] = { halfWidth, length, period, 0.0f };
         setPipeline(pipeline);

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
            CableJoint a = mCableJoints[static_cast<size_t>(piece)];
            CableJoint b = mCableJoints[static_cast<size_t>(piece) + 1];
            float anx = 0.0f, any = 0.0f, bnx = 0.0f, bny = 0.0f;
            mitre(piece, piece, anx, any);
            mitre(piece + 1, piece, bnx, bny);
            // Room for the round caps, which the shaders draw past both ends.
            const float dx = (b.x - a.x) / (b.along - a.along);
            const float dy = (b.y - a.y) / (b.along - a.along);
            if (piece == 0)
               a = { a.x - dx * extent, a.y - dy * extent, a.along - extent };
            if (piece == count - 2)
               b = { b.x + dx * extent, b.y + dy * extent, b.along + extent };

            const Color& c = strip.color;
            pushVertex(a.x - anx * extent, a.y - any * extent, a.along, -extent, c, shape);
            pushVertex(a.x + anx * extent, a.y + any * extent, a.along, extent, c, shape);
            pushVertex(b.x + bnx * extent, b.y + bny * extent, b.along, extent, c, shape);
            pushVertex(a.x - anx * extent, a.y - any * extent, a.along, -extent, c, shape);
            pushVertex(b.x + bnx * extent, b.y + bny * extent, b.along, extent, c, shape);
            pushVertex(b.x - bnx * extent, b.y - bny * extent, b.along, -extent, c, shape);
         }
      }

      void BatchedRenderer2D::drawSolidQuad(float x, float y, float w, float h, const Color& color)
      {
         pushQuad(BatchPipeline::Solid, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, color);
      }

      void BatchedRenderer2D::drawDotGrid(float x, float y, float w, float h, float spacing, float originX,
                                          float originY, float dotRadius)
      {
         const float* t = mCurrentState.transform;
         if (!hasPipeline(BatchPipeline::DotGrid) || t[1] != 0.0f || t[2] != 0.0f)
         {
            Renderer2D::drawDotGrid(x, y, w, h, spacing, originX, originY, dotRadius);
            return;
         }
         if (!(spacing > 0.0f) || !(w > 0.0f) || !(h > 0.0f))
            return;
         float x0 = x, y0 = y, x1 = x + w, y1 = y + h;
         float ox = originX, oy = originY;
         transformPoint(x0, y0);
         transformPoint(x1, y1);
         transformPoint(ox, oy);
         const float px = spacing * std::fabs(t[0]);
         const float py = spacing * std::fabs(t[3]);
         // uv counts grid cells from the origin dot; shape carries the cell size and dot radius in px.
         const float shape[4] = { px, py, dotRadius * std::min(std::fabs(t[0]), std::fabs(t[3])), 0.0f };
         setPipeline(BatchPipeline::DotGrid);
         const Color& c = mCurrentState.fillColor;
         const float u0 = (x0 - ox) / px, u1 = (x1 - ox) / px;
         const float v0 = (y0 - oy) / py, v1 = (y1 - oy) / py;
         pushVertex(x0, y0, u0, v0, c, shape);
         pushVertex(x1, y0, u1, v0, c, shape);
         pushVertex(x1, y1, u1, v1, c, shape);
         pushVertex(x0, y0, u0, v0, c, shape);
         pushVertex(x1, y1, u1, v1, c, shape);
         pushVertex(x0, y1, u0, v1, c, shape);
      }

   } // namespace wasm
} // namespace bespoke
