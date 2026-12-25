/**
 * BespokeSynth WASM - WebGPU Renderer: per-frame submission
 *
 * Geometry (paths, SDF shapes, text, shader quads) is built by BatchedRenderer2D; this file
 * submits a frame with the pipeline built for each BatchPipeline (Render2DShaders.h).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include <cstddef>
#include <algorithm>
#include "BespokeWasm/WebGPURenderer.h"
#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/SdfFont.h"

namespace bespoke
{
   namespace wasm
   {

      WebGPURenderer::WebGPURenderer(WebGPUContext& context)
      : mContext(context)
      {
      }

      WGPURenderPipeline WebGPURenderer::pipelineFor(BatchPipeline pipeline) const
      {
         const size_t index = static_cast<size_t>(pipeline);
         return index < mPipelines.size() ? mPipelines[index] : nullptr;
      }

      bool WebGPURenderer::hasPipeline(BatchPipeline pipeline) const
      {
         // One still compiling counts: its draws are recorded and skipped until it arrives.
         return mPipelineStates[static_cast<size_t>(pipeline)] != PipelineState::Unavailable;
      }

      bool WebGPURenderer::sdfTextAvailable() const
      {
         return mHasAtlas && useSdfTextForFace(mFontName.c_str());
      }

      void WebGPURenderer::onBeginFrame()
      {
         mAnalyzerRequested = false;
         mModuleWindows = 0;
         mContext.beginFrame();

         // View size and time change per frame (atlas/analyzer fields are fixed at init).
         mUniforms.viewSize[0] = static_cast<float>(mContext.width()) / mPixelRatio;
         mUniforms.viewSize[1] = static_cast<float>(mContext.height()) / mPixelRatio;
         mUniforms.time = mTime;
         wgpuQueueWriteBuffer(mContext.getQueue(), mUniformBuffer, 0, &mUniforms, sizeof(mUniforms));
      }

      void WebGPURenderer::submitFrame()
      {
         // A live analyzer was drawn: run this frame's FFT before the render pass is submitted.
         if (mAnalyzerRequested)
            dispatchAnalyzer();

         const std::vector<Vertex2D>& vertices = frameVertices();
         if (!vertices.empty())
         {
            ensureVertexCapacity(static_cast<uint32_t>(vertices.size()));
            const size_t bytes = vertices.size() * sizeof(Vertex2D);
            wgpuQueueWriteBuffer(mContext.getQueue(), mVertexBuffer, 0, vertices.data(), bytes);

            WGPURenderPassEncoder pass = mContext.getCurrentPass();
            if (pass)
            {
               wgpuRenderPassEncoderSetBindGroup(pass, 0, mBindGroup, 0, nullptr);
               wgpuRenderPassEncoderSetVertexBuffer(pass, 0, mVertexBuffer, 0, bytes);
               const PixelRect full{ 0, 0, mContext.width(), mContext.height() };
               bool clipped = false;
               for (const BatchDrawCall& dc : frameDrawCalls())
               {
                  WGPURenderPipeline pipeline = pipelineFor(dc.pipeline);
                  if (dc.vertexCount == 0 || !pipeline)
                     continue;
                  if (dc.hasScissor || clipped)
                  {
                     const PixelRect clip = dc.hasScissor ? scissorToPixels(dc.scissor, mPixelRatio, full.width, full.height)
                                                          : full;
                     if (clip.empty())
                        continue;
                     wgpuRenderPassEncoderSetScissorRect(pass, static_cast<uint32_t>(clip.x), static_cast<uint32_t>(clip.y),
                                                         static_cast<uint32_t>(clip.width), static_cast<uint32_t>(clip.height));
                     clipped = dc.hasScissor;
                  }
                  wgpuRenderPassEncoderSetPipeline(pass, pipeline);
                  wgpuRenderPassEncoderDraw(pass, dc.vertexCount, 1, dc.firstVertex, 0);
               }
            }
         }

         mContext.endFrame();
      }

      bool WebGPURenderer::drawLiveWaveform(float x, float y, float w, float h, const Color& traceColor)
      {
         if (!pipelineFor(BatchPipeline::LiveWaveform) || !mAnalyzerPipeline)
            return false;
         // fs_live_waveform only reads the sample buffer, but it is refreshed by the same upload.
         mAnalyzerRequested = true;
         pushQuad(BatchPipeline::LiveWaveform, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, traceColor);
         return true;
      }

      bool WebGPURenderer::drawLiveSpectrum(float x, float y, float w, float h)
      {
         if (!pipelineFor(BatchPipeline::LiveSpectrum) || !mAnalyzerPipeline)
            return false;
         mAnalyzerRequested = true;
         // Same base color drawSpectrum() passes to its bar/peak shaders.
         pushQuad(BatchPipeline::LiveSpectrum, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, Color(0.0f, 1.0f, 0.0f, 1.0f));
         return true;
      }

      int WebGPURenderer::takeWindow(BatchPipeline pipeline, const float* window)
      {
         if (!window || !pipelineFor(pipeline) || !mAnalyzerPipeline || mModuleWindows + 1 >= AudioAnalysis::kGpuWindows)
            return 0;
         const int index = ++mModuleWindows;
         std::copy(window, window + AudioAnalysis::kFftSize,
                   mAnalyzerUpload.begin() + static_cast<std::ptrdiff_t>(index) * AudioAnalysis::kFftSize);
         mAnalyzerRequested = true;
         return index;
      }

      bool WebGPURenderer::drawLiveWaveformWindow(float x, float y, float w, float h, const float* window,
                                                  const Color& traceColor)
      {
         const int index = takeWindow(BatchPipeline::LiveWaveform, window);
         if (index == 0)
            return false;
         const float shape[4] = { static_cast<float>(index), 0.0f, 0.0f, 0.0f };
         pushQuad(BatchPipeline::LiveWaveform, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, traceColor, shape);
         return true;
      }

      bool WebGPURenderer::drawLiveSpectrumWindow(float x, float y, float w, float h, const float* window)
      {
         const int index = takeWindow(BatchPipeline::LiveSpectrum, window);
         if (index == 0)
            return false;
         const float shape[4] = { static_cast<float>(index), 0.0f, 0.0f, 0.0f };
         pushQuad(BatchPipeline::LiveSpectrum, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, Color(0.0f, 1.0f, 0.0f, 1.0f),
                  shape);
         return true;
      }

      // Factory (declared in Renderer2D.h)
      std::unique_ptr<Renderer2D> createWebGPURenderer(WebGPUContext& context)
      {
         return std::make_unique<WebGPURenderer>(context);
      }

   } // namespace wasm
} // namespace bespoke
