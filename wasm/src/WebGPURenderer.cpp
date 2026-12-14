/**
 * BespokeSynth WASM - WebGPU Renderer: per-frame submission
 *
 * Geometry (paths, SDF shapes, text, shader quads) is built by BatchedRenderer2D; this file
 * maps its pipelines to render2d.wgsl entry points and submits a frame.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WebGPURenderer.h"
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
         switch (pipeline)
         {
            case BatchPipeline::Solid: return mPipelines.solid;
            case BatchPipeline::PixelText: return mPipelines.pixel_text;
            case BatchPipeline::SdfText: return mPipelines.sdf_text;
            case BatchPipeline::SdfShape: return mPipelines.sdf_shape;
            case BatchPipeline::DotGrid: return mPipelines.dot_grid;
            case BatchPipeline::KnobHighlight: return mPipelines.knob_highlight;
            case BatchPipeline::DialTicks: return mPipelines.dial_ticks;
            case BatchPipeline::WireGlow: return mPipelines.wire_glow;
            case BatchPipeline::ConnectionPulse: return mPipelines.connection_pulse;
            case BatchPipeline::SliderTrack: return mPipelines.slider_track;
            case BatchPipeline::SliderFill: return mPipelines.slider_fill;
            case BatchPipeline::SliderHandle: return mPipelines.slider_handle;
            case BatchPipeline::Button: return mPipelines.button;
            case BatchPipeline::ButtonHover: return mPipelines.button_hover;
            case BatchPipeline::ToggleSwitch: return mPipelines.toggle_switch;
            case BatchPipeline::ToggleThumb: return mPipelines.toggle_thumb;
            case BatchPipeline::VUMeter: return mPipelines.vu_meter;
            case BatchPipeline::ADSRGrid: return mPipelines.adsr_grid;
            case BatchPipeline::PanelBackground: return mPipelines.panel_background;
            case BatchPipeline::PanelBordered: return mPipelines.panel_bordered;
            case BatchPipeline::LEDOn: return mPipelines.led_indicator;
            case BatchPipeline::LEDOff: return mPipelines.led_off;
            case BatchPipeline::SpectrumBar: return mPipelines.spectrum_bar;
            case BatchPipeline::SpectrumPeak: return mPipelines.spectrum_peak;
            case BatchPipeline::ProgressBar: return mPipelines.progress_bar;
            case BatchPipeline::ModWheel: return mPipelines.mod_wheel;
            case BatchPipeline::ScopeGrid: return mPipelines.scope_grid;
            case BatchPipeline::FaderGroove: return mPipelines.fader_groove;
            case BatchPipeline::FaderCap: return mPipelines.fader_cap;
            case BatchPipeline::LiveWaveform: return mPipelines.live_waveform;
            case BatchPipeline::LiveSpectrum: return mPipelines.live_spectrum;
            case BatchPipeline::Count: break;
         }
         return nullptr;
      }

      bool WebGPURenderer::hasPipeline(BatchPipeline pipeline) const
      {
         return pipelineFor(pipeline) != nullptr;
      }

      bool WebGPURenderer::sdfTextAvailable() const
      {
         return mHasAtlas && useSdfTextForFace(mFontName.c_str());
      }

      void WebGPURenderer::onBeginFrame()
      {
         mAnalyzerRequested = false;
         mContext.beginFrame();

         // View size and time change per frame (atlas/analyzer fields are fixed at init).
         mUniforms.viewSize[0] = static_cast<float>(mWidth);
         mUniforms.viewSize[1] = static_cast<float>(mHeight);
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
            const uint64_t bytes = vertices.size() * sizeof(Vertex2D);
            wgpuQueueWriteBuffer(mContext.getQueue(), mVertexBuffer, 0, vertices.data(), bytes);

            WGPURenderPassEncoder pass = mContext.getCurrentPass();
            if (pass)
            {
               wgpuRenderPassEncoderSetBindGroup(pass, 0, mBindGroup, 0, nullptr);
               wgpuRenderPassEncoderSetVertexBuffer(pass, 0, mVertexBuffer, 0, bytes);
               for (const BatchDrawCall& dc : frameDrawCalls())
               {
                  WGPURenderPipeline pipeline = pipelineFor(dc.pipeline);
                  if (dc.vertexCount == 0 || !pipeline)
                     continue;
                  wgpuRenderPassEncoderSetPipeline(pass, pipeline);
                  wgpuRenderPassEncoderDraw(pass, dc.vertexCount, 1, dc.firstVertex, 0);
               }
            }
         }

         mContext.endFrame();
      }

      bool WebGPURenderer::drawLiveWaveform(float x, float y, float w, float h, const Color& traceColor)
      {
         if (!mPipelines.live_waveform || !mAnalyzerPipeline)
            return false;
         // fs_live_waveform only reads the sample buffer, but it is refreshed by the same upload.
         mAnalyzerRequested = true;
         pushQuad(BatchPipeline::LiveWaveform, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, traceColor);
         return true;
      }

      bool WebGPURenderer::drawLiveSpectrum(float x, float y, float w, float h)
      {
         if (!mPipelines.live_spectrum || !mAnalyzerPipeline)
            return false;
         mAnalyzerRequested = true;
         // Same base color drawSpectrum() passes to its bar/peak shaders.
         pushQuad(BatchPipeline::LiveSpectrum, x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, Color(0.0f, 1.0f, 0.0f, 1.0f));
         return true;
      }

      // Factory (declared in Renderer2D.h)
      std::unique_ptr<Renderer2D> createWebGPURenderer(WebGPUContext& context)
      {
         return std::make_unique<WebGPURenderer>(context);
      }

   } // namespace wasm
} // namespace bespoke
