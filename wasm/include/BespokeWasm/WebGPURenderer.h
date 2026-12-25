/**
 * BespokeSynth WASM - WebGPU Renderer
 * Provides 2D rendering primitives using WebGPU for UI elements
 * 
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/BatchedRenderer2D.h"
#include "BespokeWasm/Render2DShaders.h"
#include "BespokeWasm/WebGPUContext.h"
#include <array>
#include <cstdint>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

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
         bool drawLiveWaveformWindow(float x, float y, float w, float h, const float* window,
                                     const Color& traceColor) override;
         bool drawLiveSpectrumWindow(float x, float y, float w, float h, const float* window) override;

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

         // One pipeline per BatchPipeline: vs_main + kBatchPipelineEntryPoints (Render2DShaders.h).
         std::array<WGPURenderPipeline, static_cast<size_t>(BatchPipeline::Count)> mPipelines{};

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
         int mModuleWindows = 0; // module windows taken this frame (window 0 is the docked one)
         /** Copies `window` into the next free GPU window; 0 when there is none. */
         int takeWindow(BatchPipeline pipeline, const float* window);
      };

   } // namespace wasm
} // namespace bespoke
