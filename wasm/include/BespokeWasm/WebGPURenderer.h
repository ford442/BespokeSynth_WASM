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
#include <functional>
#include <memory>
#include <string>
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

         /** Creates resources and starts compiling every pipeline; whenReady() says when to draw. */
         bool initialize() override;
         void whenReady(std::function<void(bool ok, const std::string& error)> onReady,
                        std::function<void()> onProgress) override;
         int pendingPipelines() const override { return mPendingPipelines; }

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
         void onRenderPipeline(BatchPipeline which, WGPURenderPipeline pipeline, const std::string& error);
         void onAnalyzerPipeline(WGPUComputePipeline pipeline, const std::string& error);
         void reportReady();
         void createBuffers();
         /** Whether this device's bind group has the kRender2DBindings row. */
         bool bindsSlot(const ShaderBindingSlot& slot) const;
         void createBindGroup();
         void dispatchAnalyzer();
         /** Replaces the vertex buffer, and the bind group it is in, with a larger one so `bytes` fit. */
         void ensureVertexCapacity(uint32_t bytes);
         WGPURenderPipeline pipelineFor(BatchPipeline pipeline) const;

         WebGPUContext& mContext;

         // Pipeline callbacks resolve on the JS event loop, possibly after the renderer is gone:
         // they hold this and find `owner` null then.
         struct PipelineOwner
         {
            WebGPURenderer* owner = nullptr;
         };
         struct PipelineRequest
         {
            std::shared_ptr<PipelineOwner> target;
            BatchPipeline which = BatchPipeline::Count;
         };
         static void renderPipelineCallback(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline,
                                            WGPUStringView message, void* userdata1, void* userdata2);
         static void analyzerPipelineCallback(WGPUCreatePipelineAsyncStatus status, WGPUComputePipeline pipeline,
                                              WGPUStringView message, void* userdata1, void* userdata2);

         enum class PipelineState : uint8_t
         {
            Unavailable, // not built on this device, or it failed: the caller falls back
            Compiling, // drawn with once it arrives
            Ready
         };

         // One pipeline per BatchPipeline (kBatchPipelineShaders, Render2DShaders.h).
         std::array<WGPURenderPipeline, static_cast<size_t>(BatchPipeline::Count)> mPipelines{};
         std::array<PipelineState, static_cast<size_t>(BatchPipeline::Count)> mPipelineStates{};
         std::shared_ptr<PipelineOwner> mPipelineOwner;
         int mPendingPipelines = 0;
         int mPendingBasicPipelines = 0;
         std::string mPipelineError; // the first basic pipeline that failed
         std::function<void(bool, const std::string&)> mOnReady;
         std::function<void()> mOnProgress;

         WGPUBuffer mVertexBuffer = nullptr; // every stream of the frame, one after the other
         uint32_t mVertexCapacity = 0; // bytes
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
