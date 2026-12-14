/**
 * BespokeSynth WASM - WebGPU Renderer
 * Provides 2D rendering primitives using WebGPU for UI elements
 * 
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BatchedRenderer2D.h"
#include "BespokeWasm/PixelFont.h"
#include "BespokeWasm/WebGPUContext.h"
#include <vector>
#include <string>
#include <cstdint>
#include <map>

namespace bespoke
{
   namespace wasm
   {

      // Shader Pipelines storage
      struct Pipelines
      {
         WGPURenderPipeline solid;
         WGPURenderPipeline knob_highlight;
         WGPURenderPipeline wire_glow;
         WGPURenderPipeline vu_meter;
         WGPURenderPipeline connection_pulse;
         WGPURenderPipeline slider_track;
         WGPURenderPipeline slider_fill;
         WGPURenderPipeline slider_handle;
         WGPURenderPipeline button;
         WGPURenderPipeline button_hover;
         WGPURenderPipeline toggle_switch;
         WGPURenderPipeline toggle_thumb;
         WGPURenderPipeline adsr_envelope;
         WGPURenderPipeline adsr_grid;
         WGPURenderPipeline waveform;
         WGPURenderPipeline waveform_filled;
         WGPURenderPipeline spectrum_bar;
         WGPURenderPipeline spectrum_peak;
         WGPURenderPipeline panel_background;
         WGPURenderPipeline panel_bordered;
         WGPURenderPipeline text_glow;
         WGPURenderPipeline text_shadow;
         WGPURenderPipeline progress_bar;
         WGPURenderPipeline scope_display;
         WGPURenderPipeline scope_grid;
         WGPURenderPipeline led_indicator;
         WGPURenderPipeline led_off;
         WGPURenderPipeline dial_ticks;
         WGPURenderPipeline fader_groove;
         WGPURenderPipeline fader_cap;
         WGPURenderPipeline mod_wheel;
         WGPURenderPipeline pixel_text;
         WGPURenderPipeline sdf_text;
         WGPURenderPipeline live_waveform;
         WGPURenderPipeline live_spectrum;
         WGPURenderPipeline sdf_shape;
         WGPURenderPipeline dot_grid;
      };

      // Mirrors `struct Uniforms` in render2d.wgsl (binding 0).
      struct FrameUniforms
      {
         float viewSize[2] = { 0.0f, 0.0f };
         float time = 0.0f;
         float padding = 0.0f;
         float atlasSize[2] = { 1.0f, 1.0f };
         float sdfPxRange = 1.0f;
         float analyzerBins = 0.0f;
      };

      /**
 * WebGPU backend: geometry comes from BatchedRenderer2D; this maps each BatchPipeline to a
 * render2d.wgsl pipeline, grows its vertex buffer to the frame and runs the analyzer FFT.
 */
      class WebGPURenderer : public BatchedRenderer2D
      {
      public:
         WebGPURenderer(WebGPUContext& context);
         ~WebGPURenderer() override;

         RendererBackendType getBackendType() const override { return RendererBackendType::WebGPU; }

         bool initialize() override;

         bool drawLiveWaveform(float x, float y, float w, float h, const Color& traceColor) override;
         bool drawLiveSpectrum(float x, float y, float w, float h) override;

      protected:
         bool hasPipeline(BatchPipeline pipeline) const override;
         bool sdfTextAvailable() const override;
         void onBeginFrame() override;
         void submitFrame() override;

      private:
         // WebGPURendererPipelines.cpp
         void createPipelines();
         void createTextAtlas();
         void createAnalyzer();
         void createBuffers();
         void dispatchAnalyzer();
         /** Replaces the vertex buffer with a larger one (power of two) so `vertices` fit. */
         void ensureVertexCapacity(uint32_t vertices);
         WGPURenderPipeline pipelineFor(BatchPipeline pipeline) const;

         WebGPUContext& mContext;

         Pipelines mPipelines{};

         WGPUBuffer mVertexBuffer = nullptr;
         uint32_t mVertexCapacity = 0;
         WGPUBuffer mUniformBuffer = nullptr;
         WGPUBindGroup mBindGroup = nullptr;
         WGPUBindGroupLayout mBindGroupLayout = nullptr; // Shared by every render pipeline
         FrameUniforms mUniforms;

         // SDF text atlas (SdfFont), bound at 1/2.
         WGPUTexture mAtlasTexture = nullptr;
         WGPUTextureView mAtlasView = nullptr;
         WGPUSampler mAtlasSampler = nullptr;
         bool mHasAtlas = false;

         // Live analyzer: newest samples in, spectrum out (analyzer_fft.wgsl), bound at 3/4.
         WGPUBuffer mAnalysisSampleBuffer = nullptr;
         WGPUBuffer mAnalysisSpectrumBuffer = nullptr;
         WGPUBuffer mAnalyzerParamsBuffer = nullptr;
         WGPUComputePipeline mAnalyzerPipeline = nullptr;
         WGPUBindGroup mAnalyzerBindGroup = nullptr;
         std::vector<float> mAnalyzerUpload;
         bool mAnalyzerRequested = false;
      };

   } // namespace wasm
} // namespace bespoke
