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

         const uint32_t bytes = frameStats().bytes;
         if (bytes > 0)
         {
            ensureVertexCapacity(bytes);
            const FrameUpload upload = frameUpload();
            for (const StreamUpload& stream : upload)
               if (stream.bytes > 0)
                  wgpuQueueWriteBuffer(mContext.getQueue(), mVertexBuffer, stream.offset, stream.data, stream.bytes);

            WGPURenderPassEncoder pass = mContext.getCurrentPass();
            if (pass)
            {
               wgpuRenderPassEncoderSetBindGroup(pass, 0, mBindGroup, 0, nullptr);
               VertexStream bound = VertexStream::Count;
               const PixelRect full{ 0, 0, mContext.width(), mContext.height() };
               bool clipped = false;
               for (const BatchDrawCall& dc : frameDrawCalls())
               {
                  WGPURenderPipeline pipeline = pipelineFor(dc.pipeline);
                  if (!pipeline)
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
                  const VertexStream stream = batchPipelineStream(dc.pipeline);
                  const VertexStreamLayout& layout = vertexStreamLayout(stream);
                  const StreamUpload& range = upload[static_cast<size_t>(stream)];
                  wgpuRenderPassEncoderSetPipeline(pass, pipeline);
                  if (layout.quads && mContext.vertexFetchSupported())
                  {
                     // Six vertices an element, counted from the start of the buffer.
                     wgpuRenderPassEncoderDraw(pass, 6 * dc.count, 1, 6 * (range.offset / layout.stride + dc.first), 0);
                     continue;
                  }
                  if (stream != bound)
                  {
                     wgpuRenderPassEncoderSetVertexBuffer(pass, 0, mVertexBuffer, range.offset, range.bytes);
                     bound = stream;
                  }
                  if (layout.quads)
                     wgpuRenderPassEncoderDraw(pass, 4, dc.count, 0, dc.first);
                  else
                     wgpuRenderPassEncoderDraw(pass, dc.count, 1, dc.first, 0);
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
         pushQuad(BatchPipeline::LiveWaveform, 0, x, y, x + w, y + h, traceColor);
         return true;
      }

      bool WebGPURenderer::drawLiveSpectrum(float x, float y, float w, float h)
      {
         if (!pipelineFor(BatchPipeline::LiveSpectrum) || !mAnalyzerPipeline)
            return false;
         mAnalyzerRequested = true;
         // Same base color drawSpectrum() passes to its bar/peak shaders.
         pushQuad(BatchPipeline::LiveSpectrum, 0, x, y, x + w, y + h, Color(0.0f, 1.0f, 0.0f, 1.0f));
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
         pushQuad(BatchPipeline::LiveWaveform, 0, x, y, x + w, y + h, traceColor, { static_cast<float>(index) });
         return true;
      }

      bool WebGPURenderer::drawLiveSpectrumWindow(float x, float y, float w, float h, const float* window)
      {
         const int index = takeWindow(BatchPipeline::LiveSpectrum, window);
         if (index == 0)
            return false;
         pushQuad(BatchPipeline::LiveSpectrum, 0, x, y, x + w, y + h, Color(0.0f, 1.0f, 0.0f, 1.0f),
                  { static_cast<float>(index) });
         return true;
      }

      // Factory (declared in Renderer2D.h)
      std::unique_ptr<Renderer2D> createWebGPURenderer(WebGPUContext& context)
      {
         return std::make_unique<WebGPURenderer>(context);
      }

   } // namespace wasm
} // namespace bespoke
