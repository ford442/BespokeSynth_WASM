/**
 * BespokeSynth WASM - WebGPU Renderer: pipelines and GPU resources
 *
 * Shader modules, render/compute pipelines, the shared bind group, the SDF text
 * atlas texture and the live-analyzer compute pass. Per-frame drawing lives in
 * WebGPURenderer.cpp. WGSL sources are the .wgsl files in wasm/shaders, embedded at build
 * time into BespokeWasm/generated/WgslSources.inc (scripts/embed_shaders.cmake).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WebGPURenderer.h"
#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/SdfFont.h"
#include "BespokeWasm/generated/WgslSources.inc"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

namespace bespoke
{
   namespace wasm
   {

      namespace
      {

         WGPUStringView s(const char* str)
         {
            return WGPUStringView{ str, strlen(str) };
         }

         WGPUShaderStage toWgpuStages(uint8_t stages)
         {
            WGPUShaderStage out = WGPUShaderStage_None;
            if (stages & kShaderStageVertex)
               out |= WGPUShaderStage_Vertex;
            if (stages & kShaderStageFragment)
               out |= WGPUShaderStage_Fragment;
            return out;
         }

         WGPUVertexFormat toWgpuFormat(VertexFormat format)
         {
            switch (format)
            {
               case VertexFormat::Float2: return WGPUVertexFormat_Float32x2;
               case VertexFormat::Float3: return WGPUVertexFormat_Float32x3;
               case VertexFormat::Float4: return WGPUVertexFormat_Float32x4;
               case VertexFormat::Unorm8x4: return WGPUVertexFormat_Unorm8x4;
               case VertexFormat::Uint32: return WGPUVertexFormat_Uint32;
            }
            return WGPUVertexFormat_Float32x4;
         }

         WGPUShaderModule createWgslModule(WGPUDevice device, const char* source, const char* label)
         {
            WGPUShaderSourceWGSL wgsl = {};
            wgsl.chain.sType = WGPUSType_ShaderSourceWGSL;
            wgsl.code = s(source);

            WGPUShaderModuleDescriptor desc = {};
            desc.nextInChain = reinterpret_cast<WGPUChainedStruct*>(&wgsl);
            desc.label = s(label);
            return wgpuDeviceCreateShaderModule(device, &desc);
         }

         WGPUBuffer createBuffer(WGPUDevice device, uint64_t size, WGPUBufferUsage usage, const char* label)
         {
            WGPUBufferDescriptor desc = {};
            desc.label = s(label);
            desc.size = size;
            desc.usage = usage;
            return wgpuDeviceCreateBuffer(device, &desc);
         }

         // What a frame of the canvas cannot do without: the panels, controls and text, the grid and
         // the cables. These are compiled first and the app starts drawing when they are
         // there; the live analyzer views follow within a few frames.
         constexpr BatchPipeline kBasicPipelines[] = {
            BatchPipeline::Quad,
            BatchPipeline::Widget,
            BatchPipeline::Solid,
            BatchPipeline::PixelText,
            BatchPipeline::DotGrid,
            BatchPipeline::CableGlow,
            BatchPipeline::CableCore,
         };

         bool isBasic(BatchPipeline pipeline)
         {
            return std::find(std::begin(kBasicPipelines), std::end(kBasicPipelines), pipeline) != std::end(kBasicPipelines);
         }

         /** render2d.wgsl for this canvas: the output colour mode is a constant, not a branch per pixel. */
         std::string render2dSource(CanvasColorMode mode)
         {
            std::string source = kRender2DWgsl;
            constexpr const char* kDefault = "const OUTPUT_COLOR_MODE: u32 = 0u;";
            const size_t at = source.find(kDefault);
            if (at == std::string::npos)
               printf("WebGPURenderer: render2d.wgsl has no OUTPUT_COLOR_MODE; drawing sRGB\n");
            else
               source.replace(at, strlen(kDefault),
                              "const OUTPUT_COLOR_MODE: u32 = " + std::to_string(static_cast<int>(mode)) + "u;");
            return source;
         }

         std::string pipelineError(WGPUCreatePipelineAsyncStatus status, WGPUStringView message)
         {
            if (status == WGPUCreatePipelineAsyncStatus_Success)
               return {};
            if (message.data && message.length > 0)
               return std::string(message.data, message.length);
            return "pipeline creation failed (status " + std::to_string(static_cast<int>(status)) + ")";
         }

      } // namespace

      WebGPURenderer::~WebGPURenderer()
      {
         if (mPipelineOwner)
            mPipelineOwner->owner = nullptr;
         if (mBindGroup)
            wgpuBindGroupRelease(mBindGroup);
         if (mBindGroupLayout)
            wgpuBindGroupLayoutRelease(mBindGroupLayout);
         if (mUniformBuffer)
            wgpuBufferRelease(mUniformBuffer);
         if (mVertexBuffer)
            wgpuBufferRelease(mVertexBuffer);

         if (mAtlasView)
            wgpuTextureViewRelease(mAtlasView);
         if (mAtlasTexture)
            wgpuTextureRelease(mAtlasTexture);
         if (mAtlasSampler)
            wgpuSamplerRelease(mAtlasSampler);

         if (mAnalyzerBindGroup)
            wgpuBindGroupRelease(mAnalyzerBindGroup);
         if (mAnalyzerPipeline)
            wgpuComputePipelineRelease(mAnalyzerPipeline);
         if (mAnalyzerParamsBuffer)
            wgpuBufferRelease(mAnalyzerParamsBuffer);
         if (mAnalysisSampleBuffer)
            wgpuBufferRelease(mAnalysisSampleBuffer);
         if (mAnalysisSpectrumBuffer)
            wgpuBufferRelease(mAnalysisSpectrumBuffer);

         for (WGPURenderPipeline pipeline : mPipelines)
            if (pipeline)
               wgpuRenderPipelineRelease(pipeline);
      }

      bool WebGPURenderer::initialize()
      {
         if (!mContext.isInitialized())
            return false;

         mPipelineOwner = std::make_shared<PipelineOwner>();
         mPipelineOwner->owner = this;
         createPipelines();
         createTextAtlas();
         if (mContext.gpuAnalyzerSupported())
            createAnalyzer();
         createBuffers();
         return true;
      }

      void WebGPURenderer::whenReady(std::function<void(bool, const std::string&)> onReady, std::function<void()> onProgress)
      {
         mOnReady = std::move(onReady);
         mOnProgress = std::move(onProgress);
         if (mPendingBasicPipelines == 0)
            reportReady();
      }

      void WebGPURenderer::reportReady()
      {
         if (!mOnReady)
            return;
         // The callback may destroy this renderer: nothing of it is touched afterwards.
         const auto onReady = std::move(mOnReady);
         mOnReady = nullptr;
         const std::string error = mPipelineError;
         onReady(error.empty(), error);
      }

      void WebGPURenderer::renderPipelineCallback(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline,
                                                  WGPUStringView message, void* userdata1, void* userdata2)
      {
         (void)userdata2;
         const std::unique_ptr<PipelineRequest> request(static_cast<PipelineRequest*>(userdata1));
         if (WebGPURenderer* owner = request->target->owner)
            owner->onRenderPipeline(request->which, pipeline, pipelineError(status, message));
         else if (pipeline)
            wgpuRenderPipelineRelease(pipeline);
      }

      void WebGPURenderer::analyzerPipelineCallback(WGPUCreatePipelineAsyncStatus status, WGPUComputePipeline pipeline,
                                                    WGPUStringView message, void* userdata1, void* userdata2)
      {
         (void)userdata2;
         const std::unique_ptr<PipelineRequest> request(static_cast<PipelineRequest*>(userdata1));
         if (WebGPURenderer* owner = request->target->owner)
            owner->onAnalyzerPipeline(pipeline, pipelineError(status, message));
         else if (pipeline)
            wgpuComputePipelineRelease(pipeline);
      }

      void WebGPURenderer::onRenderPipeline(BatchPipeline which, WGPURenderPipeline pipeline, const std::string& error)
      {
         const size_t index = static_cast<size_t>(which);
         const bool ok = pipeline != nullptr && error.empty();
         mPipelines[index] = pipeline;
         mPipelineStates[index] = ok ? PipelineState::Ready : PipelineState::Unavailable;
         --mPendingPipelines;
         if (!ok)
         {
            printf("WebGPURenderer: %s failed to compile: %s\n", batchPipelineShaders(which).fragment, error.c_str());
            // Visible in getGpuHealth(): the app runs on without it.
            GpuErrorCounter::record(mContext.getErrorCallbackToken());
         }
         if (isBasic(which))
         {
            if (!ok && mPipelineError.empty())
               mPipelineError = std::string(batchPipelineShaders(which).fragment) + ": " + error;
            if (--mPendingBasicPipelines == 0)
            {
               reportReady();
               return;
            }
         }
         if (mOnProgress)
            mOnProgress();
      }

      void WebGPURenderer::onAnalyzerPipeline(WGPUComputePipeline pipeline, const std::string& error)
      {
         mAnalyzerPipeline = pipeline;
         --mPendingPipelines;
         if (!error.empty())
         {
            printf("WebGPURenderer: the analyzer FFT failed to compile, using the CPU: %s\n", error.c_str());
            GpuErrorCounter::record(mContext.getErrorCallbackToken());
         }
         if (mOnProgress)
            mOnProgress();
      }

      void WebGPURenderer::createPipelines()
      {
         WGPUDevice device = mContext.getDevice();
         const std::string source = render2dSource(mContext.colorMode());
         WGPUShaderModule shaderModule = createWgslModule(device, source.c_str(), "render2d.wgsl");

         WGPUVertexAttribute attributes[std::size(kVertexStreams)][kMaxVertexAttributes] = {};
         WGPUVertexBufferLayout vertexBuffers[std::size(kVertexStreams)] = {};
         for (size_t i = 0; i < std::size(kVertexStreams); ++i)
         {
            const VertexStreamLayout& layout = kVertexStreams[i];
            for (uint32_t location = 0; location < layout.attributeCount; ++location)
            {
               attributes[i][location].format = toWgpuFormat(layout.attributes[location].format);
               attributes[i][location].offset = layout.attributes[location].offset;
               attributes[i][location].shaderLocation = location;
            }
            vertexBuffers[i].arrayStride = layout.stride;
            vertexBuffers[i].stepMode = layout.quads ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
            vertexBuffers[i].attributeCount = layout.attributeCount;
            vertexBuffers[i].attributes = attributes[i];
         }

         // One bind group shared by every render pipeline; its rows are kRender2DBindings, the table
         // WebGL2Renderer binds the generated GLSL through.
         const bool analyzer = mContext.gpuAnalyzerSupported();
         WGPUBindGroupLayoutEntry entries[kRender2DBindingCount] = {};
         size_t entryCount = 0;
         for (const ShaderBindingSlot& slot : kRender2DBindings)
         {
            if (!bindsSlot(slot))
               continue;
            const size_t i = entryCount++;
            entries[i].binding = slot.binding;
            entries[i].visibility = toWgpuStages(slot.stages);
            switch (slot.kind)
            {
               case ShaderResourceKind::UniformBuffer:
                  entries[i].buffer.type = WGPUBufferBindingType_Uniform;
                  entries[i].buffer.minBindingSize = sizeof(FrameUniforms);
                  break;
               case ShaderResourceKind::FilteringSampler:
                  entries[i].sampler.type = WGPUSamplerBindingType_Filtering;
                  break;
               case ShaderResourceKind::Texture2D:
                  entries[i].texture.sampleType = WGPUTextureSampleType_Float;
                  entries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
                  break;
               case ShaderResourceKind::ReadOnlyStorage:
                  entries[i].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
                  break;
            }
         }

         WGPUBindGroupLayoutDescriptor bindGroupLayoutDesc = {};
         bindGroupLayoutDesc.entryCount = entryCount;
         bindGroupLayoutDesc.entries = entries;
         mBindGroupLayout = wgpuDeviceCreateBindGroupLayout(device, &bindGroupLayoutDesc);

         WGPUPipelineLayoutDescriptor pipelineLayoutDesc = {};
         pipelineLayoutDesc.bindGroupLayoutCount = 1;
         pipelineLayoutDesc.bindGroupLayouts = &mBindGroupLayout;
         WGPUPipelineLayout pipelineLayout = wgpuDeviceCreatePipelineLayout(device, &pipelineLayoutDesc);

         WGPURenderPipelineDescriptor pipelineDesc = {};
         pipelineDesc.layout = pipelineLayout;
         pipelineDesc.vertex.module = shaderModule;

         WGPUBlendState blendState = {};
         blendState.color.srcFactor = WGPUBlendFactor_SrcAlpha;
         blendState.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
         blendState.color.operation = WGPUBlendOperation_Add;
         blendState.alpha.srcFactor = WGPUBlendFactor_One;
         blendState.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
         blendState.alpha.operation = WGPUBlendOperation_Add;

         WGPUColorTargetState colorTarget = {};
         colorTarget.format = mContext.getSwapChainFormat();
         colorTarget.writeMask = WGPUColorWriteMask_All;
         colorTarget.blend = &blendState;

         WGPUFragmentState fragmentState = {};
         fragmentState.module = shaderModule;
         fragmentState.targetCount = 1;
         fragmentState.targets = &colorTarget;
         pipelineDesc.fragment = &fragmentState;

         pipelineDesc.primitive.frontFace = WGPUFrontFace_CCW;
         pipelineDesc.primitive.cullMode = WGPUCullMode_None;
         pipelineDesc.multisample.count = 1;
         pipelineDesc.multisample.mask = ~0u;

         const auto compile = [&](BatchPipeline which)
         {
            const BatchPipelineShaders& shaders = batchPipelineShaders(which);
            const size_t stream = static_cast<size_t>(batchPipelineStream(which));
            pipelineDesc.label = s(shaders.fragment);
            const bool fetch = kVertexStreams[stream].quads && mContext.vertexFetchSupported();
            pipelineDesc.vertex.entryPoint = s(fetch ? shaders.vertexFetch : shaders.vertex);
            pipelineDesc.vertex.bufferCount = fetch ? 0 : 1;
            pipelineDesc.vertex.buffers = fetch ? nullptr : &vertexBuffers[stream];
            pipelineDesc.primitive.topology = kVertexStreams[stream].quads && !fetch
                                              ? WGPUPrimitiveTopology_TriangleStrip
                                              : WGPUPrimitiveTopology_TriangleList;
            fragmentState.entryPoint = s(shaders.fragment);
            mPipelineStates[static_cast<size_t>(which)] = PipelineState::Compiling;
            ++mPendingPipelines;
            WGPUCreateRenderPipelineAsyncCallbackInfo callback = WGPU_CREATE_RENDER_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
            callback.mode = WGPUCallbackMode_AllowSpontaneous;
            callback.callback = renderPipelineCallback;
            callback.userdata1 = new PipelineRequest{ mPipelineOwner, which };
            wgpuDeviceCreateRenderPipelineAsync(device, &pipelineDesc, callback);
         };
         mPendingBasicPipelines = static_cast<int>(std::size(kBasicPipelines));
         for (const BatchPipeline which : kBasicPipelines)
            compile(which);
         for (size_t i = 0; i < mPipelines.size(); ++i)
         {
            const BatchPipeline which = static_cast<BatchPipeline>(i);
            const bool live = which == BatchPipeline::LiveWaveform || which == BatchPipeline::LiveSpectrum;
            if (!isBasic(which) && (analyzer || !live))
               compile(which);
         }

         wgpuShaderModuleRelease(shaderModule);
         wgpuPipelineLayoutRelease(pipelineLayout);
      }

      void WebGPURenderer::createTextAtlas()
      {
         WGPUDevice device = mContext.getDevice();
         const SdfFont& font = uiSdfFont();

         // Without an atlas the binding still needs a texture; a 1x1 placeholder keeps the
         // bind group valid and text() stays on the pixel font (useSdfTextForFace()).
         const uint8_t placeholder = 0;
         const bool hasAtlas = font.isLoaded();
         const uint32_t width = hasAtlas ? static_cast<uint32_t>(font.atlasWidth()) : 1u;
         const uint32_t height = hasAtlas ? static_cast<uint32_t>(font.atlasHeight()) : 1u;

         WGPUTextureDescriptor textureDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
         textureDesc.label = s("ui-sdf-atlas");
         textureDesc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
         textureDesc.dimension = WGPUTextureDimension_2D;
         textureDesc.size = { width, height, 1 };
         textureDesc.format = WGPUTextureFormat_R8Unorm;
         mAtlasTexture = wgpuDeviceCreateTexture(device, &textureDesc);

         WGPUTexelCopyTextureInfo destination = {};
         destination.texture = mAtlasTexture;
         destination.aspect = WGPUTextureAspect_All;
         WGPUTexelCopyBufferLayout layout = {};
         layout.bytesPerRow = width;
         layout.rowsPerImage = height;
         const WGPUExtent3D size = { width, height, 1 };
         wgpuQueueWriteTexture(mContext.getQueue(), &destination, hasAtlas ? font.atlasPixels() : &placeholder,
                               static_cast<size_t>(width) * height, &layout, &size);

         mAtlasView = wgpuTextureCreateView(mAtlasTexture, nullptr);

         WGPUSamplerDescriptor samplerDesc = WGPU_SAMPLER_DESCRIPTOR_INIT;
         samplerDesc.addressModeU = WGPUAddressMode_ClampToEdge;
         samplerDesc.addressModeV = WGPUAddressMode_ClampToEdge;
         samplerDesc.addressModeW = WGPUAddressMode_ClampToEdge;
         samplerDesc.magFilter = WGPUFilterMode_Linear;
         samplerDesc.minFilter = WGPUFilterMode_Linear;
         samplerDesc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
         mAtlasSampler = wgpuDeviceCreateSampler(device, &samplerDesc);

         mUniforms.atlasSize[0] = static_cast<float>(width);
         mUniforms.atlasSize[1] = static_cast<float>(height);
         mUniforms.sdfPxRange = hasAtlas ? font.pxRange() : 1.0f;
         mHasAtlas = hasAtlas;
      }

      void WebGPURenderer::createAnalyzer()
      {
         WGPUDevice device = mContext.getDevice();

         mAnalyzerUpload.assign(static_cast<size_t>(AudioAnalysis::kFftSize * AudioAnalysis::kGpuWindows), 0.0f);
         mAnalysisSampleBuffer = createBuffer(device, sizeof(float) * mAnalyzerUpload.size(),
                                              WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst, "analyzer-samples");
         mAnalysisSpectrumBuffer =
         createBuffer(device, sizeof(float) * AudioAnalysis::kSpectrumBins * AudioAnalysis::kGpuWindows,
                      WGPUBufferUsage_Storage, "analyzer-spectrum");
         mAnalyzerParamsBuffer =
         createBuffer(device, sizeof(uint32_t) * 4, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, "analyzer-params");
         const uint32_t params[4] = { static_cast<uint32_t>(AudioAnalysis::kSpectrumBins), 0u, 0u, 0u };
         wgpuQueueWriteBuffer(mContext.getQueue(), mAnalyzerParamsBuffer, 0, params, sizeof(params));
         wgpuQueueWriteBuffer(mContext.getQueue(), mAnalysisSampleBuffer, 0, mAnalyzerUpload.data(),
                              mAnalyzerUpload.size() * sizeof(float));
         mUniforms.analyzerBins = static_cast<float>(AudioAnalysis::kSpectrumBins);

         WGPUBindGroupLayoutEntry entries[3] = {};
         entries[0].binding = 0;
         entries[0].visibility = WGPUShaderStage_Compute;
         entries[0].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
         entries[1].binding = 1;
         entries[1].visibility = WGPUShaderStage_Compute;
         entries[1].buffer.type = WGPUBufferBindingType_Storage;
         entries[2].binding = 2;
         entries[2].visibility = WGPUShaderStage_Compute;
         entries[2].buffer.type = WGPUBufferBindingType_Uniform;
         WGPUBindGroupLayoutDescriptor layoutDesc = {};
         layoutDesc.entryCount = 3;
         layoutDesc.entries = entries;
         WGPUBindGroupLayout layout = wgpuDeviceCreateBindGroupLayout(device, &layoutDesc);

         WGPUPipelineLayoutDescriptor pipelineLayoutDesc = {};
         pipelineLayoutDesc.bindGroupLayoutCount = 1;
         pipelineLayoutDesc.bindGroupLayouts = &layout;
         WGPUPipelineLayout pipelineLayout = wgpuDeviceCreatePipelineLayout(device, &pipelineLayoutDesc);

         WGPUShaderModule module = createWgslModule(device, kAnalyzerFftWgsl, "analyzer_fft.wgsl");
         WGPUComputePipelineDescriptor pipelineDesc = {};
         pipelineDesc.label = s("analyzer-fft");
         pipelineDesc.layout = pipelineLayout;
         pipelineDesc.compute.module = module;
         pipelineDesc.compute.entryPoint = s("cs_spectrum");
         ++mPendingPipelines;
         WGPUCreateComputePipelineAsyncCallbackInfo callback = WGPU_CREATE_COMPUTE_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
         callback.mode = WGPUCallbackMode_AllowSpontaneous;
         callback.callback = analyzerPipelineCallback;
         callback.userdata1 = new PipelineRequest{ mPipelineOwner, BatchPipeline::Count };
         wgpuDeviceCreateComputePipelineAsync(device, &pipelineDesc, callback);

         WGPUBindGroupEntry groupEntries[3] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
                                                WGPU_BIND_GROUP_ENTRY_INIT };
         groupEntries[0].binding = 0;
         groupEntries[0].buffer = mAnalysisSampleBuffer;
         groupEntries[1].binding = 1;
         groupEntries[1].buffer = mAnalysisSpectrumBuffer;
         groupEntries[2].binding = 2;
         groupEntries[2].buffer = mAnalyzerParamsBuffer;
         WGPUBindGroupDescriptor groupDesc = {};
         groupDesc.layout = layout;
         groupDesc.entryCount = 3;
         groupDesc.entries = groupEntries;
         mAnalyzerBindGroup = wgpuDeviceCreateBindGroup(device, &groupDesc);

         wgpuShaderModuleRelease(module);
         wgpuPipelineLayoutRelease(pipelineLayout);
         wgpuBindGroupLayoutRelease(layout);
      }

      void WebGPURenderer::createBuffers()
      {
         WGPUDevice device = mContext.getDevice();

         mUniformBuffer = createBuffer(device, sizeof(FrameUniforms), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
                                       "frame-uniforms");
         ensureVertexCapacity(kInitialBufferBytes);
      }

      bool WebGPURenderer::bindsSlot(const ShaderBindingSlot& slot) const
      {
         // A compatibility device may not allow storage buffers in a stage; nothing reads them then.
         if (slot.kind != ShaderResourceKind::ReadOnlyStorage)
            return true;
         return slot.stages & kShaderStageVertex ? mContext.vertexFetchSupported() : mContext.gpuAnalyzerSupported();
      }

      void WebGPURenderer::createBindGroup()
      {
         if (mBindGroup)
            wgpuBindGroupRelease(mBindGroup);

         // The resource behind each kRender2DBindings row, by its WGSL name.
         WGPUBindGroupEntry entries[kRender2DBindingCount];
         size_t entryCount = 0;
         for (const ShaderBindingSlot& slot : kRender2DBindings)
         {
            if (!bindsSlot(slot))
               continue;
            const size_t i = entryCount++;
            entries[i] = WGPU_BIND_GROUP_ENTRY_INIT;
            entries[i].binding = slot.binding;
            if (std::strcmp(slot.name, "uniforms") == 0)
               entries[i].buffer = mUniformBuffer;
            else if (std::strcmp(slot.name, "textureSampler") == 0)
               entries[i].sampler = mAtlasSampler;
            else if (std::strcmp(slot.name, "textureData") == 0)
               entries[i].textureView = mAtlasView;
            else if (std::strcmp(slot.name, "analysisSamples") == 0)
               entries[i].buffer = mAnalysisSampleBuffer;
            else if (std::strcmp(slot.name, "analysisSpectrum") == 0)
               entries[i].buffer = mAnalysisSpectrumBuffer;
            else if (std::strcmp(slot.name, "quadRecords") == 0 || std::strcmp(slot.name, "cableRecords") == 0)
               entries[i].buffer = mVertexBuffer;
         }

         WGPUBindGroupDescriptor bindGroupDesc = {};
         bindGroupDesc.layout = mBindGroupLayout;
         bindGroupDesc.entryCount = entryCount;
         bindGroupDesc.entries = entries;
         mBindGroup = wgpuDeviceCreateBindGroup(mContext.getDevice(), &bindGroupDesc);
      }

      void WebGPURenderer::ensureVertexCapacity(uint32_t bytes)
      {
         if (bytes <= mVertexCapacity && mVertexBuffer)
            return;
         // Earlier submissions that still use the old buffer keep it alive until they finish.
         if (mVertexBuffer)
            wgpuBufferRelease(mVertexBuffer);
         mVertexCapacity = bufferCapacityFor(bytes);
         mVertexBuffer = createBuffer(mContext.getDevice(), mVertexCapacity,
                                      WGPUBufferUsage_Vertex | WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
                                      "vertices");
         createBindGroup();
      }

      void WebGPURenderer::dispatchAnalyzer()
      {
         if (!mAnalyzerPipeline || !mAnalyzerBindGroup)
            return;

         // Only the newest FFT window of each live view crosses to the GPU (2 KB apiece); the
         // transform itself and the scope/spectrum rasterization never touch the CPU.
         AudioAnalysis::copyLatest(mAnalyzerUpload.data(), AudioAnalysis::kFftSize);
         const uint32_t windows = static_cast<uint32_t>(mModuleWindows) + 1u;
         WGPUQueue queue = mContext.getQueue();
         wgpuQueueWriteBuffer(queue, mAnalysisSampleBuffer, 0, mAnalyzerUpload.data(),
                              windows * AudioAnalysis::kFftSize * sizeof(float));

         // Submitted ahead of the frame's render command buffer, so fs_live_spectrum
         // reads this frame's result.
         WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(mContext.getDevice(), nullptr);
         WGPUComputePassDescriptor passDesc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
         passDesc.timestampWrites = mContext.passTimer().writesFor(GpuPass::AnalyzerFft);
         WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(encoder, &passDesc);
         wgpuComputePassEncoderSetPipeline(pass, mAnalyzerPipeline);
         wgpuComputePassEncoderSetBindGroup(pass, 0, mAnalyzerBindGroup, 0, nullptr);
         wgpuComputePassEncoderDispatchWorkgroups(pass, windows, 1, 1);
         wgpuComputePassEncoderEnd(pass);
         wgpuComputePassEncoderRelease(pass);
         WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
         wgpuQueueSubmit(queue, 1, &commands);
         wgpuCommandBufferRelease(commands);
         wgpuCommandEncoderRelease(encoder);

         AudioAnalysis::noteGpuSpectrumDispatch();
      }

   } // namespace wasm
} // namespace bespoke
