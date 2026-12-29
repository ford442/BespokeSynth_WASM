#include "BespokeWasm/WebGPUContext.h"
#include "BespokeWasm/GpuContextUtils.h"
#include <iostream>
#include <cstdio>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <cstring>
#include <algorithm>

// --- WebGPU Callbacks ---
// Using the new-style callback API with WGPUCallbackInfo structs

// Forward declarations
class WebGPUContext;
static void handleAdapterRequest(WebGPUContext* context, WGPURequestAdapterStatus status, WGPUAdapter adapter, const char* message);
static void handleDeviceRequest(WebGPUContext* context, WGPURequestDeviceStatus status, WGPUDevice device, const char* message);

// Adapter callback - new style with WGPUStringView
static void onAdapterRequest(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1, void* /*userdata2*/)
{
   std::string msg;
   if (message.data && message.length > 0)
   {
      msg = std::string(message.data, message.length);
   }
   printf("WebGPUContext: onAdapterRequest called, status=%d\n", (int)status);
   handleAdapterRequest(static_cast<WebGPUContext*>(userdata1), status, adapter, msg.c_str());
}

// Device callback - new style with WGPUStringView
static void onDeviceRequest(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1, void* /*userdata2*/)
{
   std::string msg;
   if (message.data && message.length > 0)
   {
      msg = std::string(message.data, message.length);
   }
   printf("WebGPUContext: onDeviceRequest called, status=%d\n", (int)status);
   handleDeviceRequest(static_cast<WebGPUContext*>(userdata1), status, device, msg.c_str());
}

// Device error callback - new style (includes device pointer as first param)
static void deviceErrorCallback(WGPUDevice const* device, WGPUErrorType type, WGPUStringView message, void* userdata1, void* /*userdata2*/)
{
   (void)device; // Unused
   GpuErrorCounter::record(reinterpret_cast<uintptr_t>(userdata1));
   std::string msg;
   if (message.data && message.length > 0)
   {
      msg = std::string(message.data, message.length);
   }
   printf("WebGPU Device Error (type=%d): %s\n", (int)type, msg.c_str());
}

// Device-lost callback - fires on context loss (GPU driver reset, tab backgrounding
// on some platforms, or explicit device.destroy()). We can't recover the same
// WGPUDevice, so we flag it and let the JS shell decide whether to reload or
// fall back to WebGL2, instead of continuing to submit commands into a dead device.
static void deviceLostCallback(WGPUDevice const* device, WGPUDeviceLostReason reason, WGPUStringView message, void* userdata1, void* userdata2)
{
   (void)device;
   (void)userdata2;
   std::string msg;
   if (message.data && message.length > 0)
   {
      msg = std::string(message.data, message.length);
   }
   printf("WebGPU Device Lost (reason=%d): %s\n", (int)reason, msg.c_str());

   // Releasing the device in releaseGpuResources() resolves this callback synchronously
   // (reason=Destroyed or CallbackCancelled); that teardown is not a loss to recover from.
   // GPUDevice.destroy() from outside (or a driver reset) is.
   auto* context = static_cast<WebGPUContext*>(userdata1);
   if (!context || context->isTearingDown() || reason == WGPUDeviceLostReason_CallbackCancelled ||
       reason == WGPUDeviceLostReason_FailedCreation)
      return;

   context->notifyDeviceLost(msg.c_str());
}

static void onPopErrorScope(WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView message,
                            void* userdata1, void* userdata2)
{
   (void)userdata2;
   auto* pending = static_cast<WebGPUContext::PendingErrorScopes*>(userdata1);
   if (status != WGPUPopErrorScopeStatus_Success)
      pending->failed = true;
   if (type != WGPUErrorType_NoError)
   {
      pending->failed = true;
      if (pending->message.empty() && message.data && message.length > 0)
         pending->message.assign(message.data, message.length);
   }
   if (--pending->remaining > 0)
      return;

   auto done = std::move(pending->onComplete);
   const bool ok = !pending->failed;
   std::string text = std::move(pending->message);
   delete pending;
   if (done)
      done(ok, text);
}

// --- Implementation ---

static void handleDeviceRequest(WebGPUContext* context, WGPURequestDeviceStatus status, WGPUDevice device, const char* message)
{
   printf("WebGPUContext: handleDeviceRequest called, status=%d\n", (int)status);

   if (status == WGPURequestDeviceStatus_Success)
   {
      printf("WebGPUContext: Device acquired, assigning to context\n");
      if (context)
         context->assignDevice(device);
   }
   else
   {
      std::cerr << "WebGPU Device Error: ";
      if (message)
         std::cerr << message;
      std::cerr << std::endl;
      if (context)
         context->notifyComplete(false);
   }
}

static void handleAdapterRequest(WebGPUContext* context, WGPURequestAdapterStatus status, WGPUAdapter adapter, const char* message)
{
   printf("WebGPUContext: handleAdapterRequest called, status=%d\n", (int)status);

   if (status == WGPURequestAdapterStatus_Success)
   {
      if (context)
         context->assignAdapter(adapter);

      if (context && adapter)
      {
         printf("WebGPUContext: Adapter found, requesting device\n");

         // Default limits cover everything the renderer and analyzer create: the
         // largest buffer is the frame's vertex buffer (far below the 256 MiB
         // default), and the FFT workgroup is 256
         // invocations (the default maximum) with 4 KiB of workgroup memory.
         // Requesting every adapter limit instead can make requestDevice fail
         // on multi-adapter machines, so only raise what scales with the user's
         // display: the surface is sized in physical pixels (CSS size *
         // devicePixelRatio) and may exceed the default 8192 on very large
         // displays.
         constexpr uint32_t kDefaultMaxTextureDimension2D = 8192;
         WGPULimits requiredLimits = WGPU_LIMITS_INIT;
         WGPULimits adapterLimits = WGPU_LIMITS_INIT;
         WGPUCompatibilityModeLimits adapterStageLimits = WGPU_COMPATIBILITY_MODE_LIMITS_INIT;
         WGPUCompatibilityModeLimits requiredStageLimits = WGPU_COMPATIBILITY_MODE_LIMITS_INIT;
         adapterLimits.nextInChain = &adapterStageLimits.chain;
         const bool limitsKnown = wgpuAdapterGetLimits(adapter, &adapterLimits) == WGPUStatus_Success;
         if (limitsKnown && adapterLimits.maxTextureDimension2D > kDefaultMaxTextureDimension2D)
            requiredLimits.maxTextureDimension2D = adapterLimits.maxTextureDimension2D;

         // A compatibility device starts from lower defaults (128 compute invocations, possibly no
         // storage buffers in fragment shaders), so what the GPU analyzer uses is asked for by name.
         // An adapter that cannot give it draws the analyzer from CPU data, as WebGL2 does.
         if (context->usesCompatibilityAdapter())
         {
            const bool analyzer = limitsKnown &&
                                  bespoke::wasm::analyzerFitsLimits(adapterStageLimits.maxStorageBuffersInFragmentStage,
                                                                    adapterLimits.maxComputeInvocationsPerWorkgroup,
                                                                    adapterLimits.maxComputeWorkgroupSizeX);
            const bool vertexFetch = limitsKnown && adapterStageLimits.maxStorageBuffersInVertexStage >=
                                                    bespoke::wasm::kVertexFetchStorageBuffers;
            context->setGpuAnalyzerSupported(analyzer);
            context->setVertexFetchSupported(vertexFetch);
            if (analyzer || vertexFetch)
               requiredLimits.nextInChain = &requiredStageLimits.chain;
            if (vertexFetch)
               requiredStageLimits.maxStorageBuffersInVertexStage = bespoke::wasm::kVertexFetchStorageBuffers;
            if (analyzer)
            {
               requiredStageLimits.maxStorageBuffersInFragmentStage = bespoke::wasm::kAnalyzerFragmentStorageBuffers;
               requiredLimits.maxComputeInvocationsPerWorkgroup = bespoke::wasm::kAnalyzerWorkgroupSize;
               requiredLimits.maxComputeWorkgroupSizeX = bespoke::wasm::kAnalyzerWorkgroupSize;
            }
         }

         // No features are required. timestamp-query is requested only for ?gpuProfile=1 and
         // only when the adapter offers it (GpuPassTimer); otherwise the device has none.
         WGPUDeviceDescriptor deviceDesc = {};
         deviceDesc.label = WGPUStringView{ "BespokeSynth WASM device", strlen("BespokeSynth WASM device") };
         deviceDesc.requiredLimits = &requiredLimits;
         static const WGPUFeatureName kProfilingFeatures[] = { WGPUFeatureName_TimestampQuery };
         if (context->gpuProfilingRequested())
         {
            if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_TimestampQuery))
            {
               deviceDesc.requiredFeatureCount = 1;
               deviceDesc.requiredFeatures = kProfilingFeatures;
            }
            else
            {
               printf("WebGPUContext: ?gpuProfile=1 but the adapter has no timestamp-query; pass timings are off\n");
            }
         }

         // Set up error callback in device descriptor
         deviceDesc.uncapturedErrorCallbackInfo.callback = deviceErrorCallback;
         deviceDesc.uncapturedErrorCallbackInfo.userdata1 = reinterpret_cast<void*>(context->getErrorCallbackToken());
         deviceDesc.uncapturedErrorCallbackInfo.userdata2 = nullptr;

         // Spontaneous: after init nothing pumps wgpuInstanceProcessEvents, so an
         // AllowProcessEvents device-lost callback would never be delivered.
         deviceDesc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
         deviceDesc.deviceLostCallbackInfo.callback = deviceLostCallback;
         deviceDesc.deviceLostCallbackInfo.userdata1 = context;
         deviceDesc.deviceLostCallbackInfo.userdata2 = nullptr;

         // Use new callback info structure for device request
         WGPURequestDeviceCallbackInfo deviceCallbackInfo = {};
         deviceCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
         deviceCallbackInfo.callback = onDeviceRequest;
         deviceCallbackInfo.userdata1 = context;
         deviceCallbackInfo.userdata2 = nullptr;

         wgpuAdapterRequestDevice(adapter, &deviceDesc, deviceCallbackInfo);
      }
   }
   else if (context && context->requestCompatibilityAdapter())
   {
      printf("WebGPUContext: no core adapter; asking for a compatibility one\n");
   }
   else
   {
      std::cerr << "WebGPU Adapter Error: ";
      if (message)
         std::cerr << message;
      std::cerr << std::endl;
      if (context)
         context->notifyComplete(false);
   }
}

// -------------------------

WebGPUContext::WebGPUContext()
{
   mCurrentState.transform[0] = 1.0f;
   mCurrentState.transform[2] = 0.0f;
   mCurrentState.transform[4] = 0.0f;
   mCurrentState.transform[1] = 0.0f;
   mCurrentState.transform[3] = 1.0f;
   mCurrentState.transform[5] = 0.0f;
   mCurrentState.color[0] = 1.0f;
   mCurrentState.color[1] = 1.0f;
   mCurrentState.color[2] = 1.0f;
   mCurrentState.color[3] = 1.0f;
}

WebGPUContext::~WebGPUContext()
{
   releaseGpuResources();
}

void WebGPUContext::releaseGpuResources()
{
   mTearingDown = true;
   if (mCurrentPass)
   {
      wgpuRenderPassEncoderRelease(mCurrentPass);
      mCurrentPass = nullptr;
   }
   if (mCurrentView)
   {
      wgpuTextureViewRelease(mCurrentView);
      mCurrentView = nullptr;
   }
   if (mCurrentSurfaceTexture)
   {
      wgpuTextureRelease(mCurrentSurfaceTexture);
      mCurrentSurfaceTexture = nullptr;
   }
   if (mCurrentEncoder)
   {
      wgpuCommandEncoderRelease(mCurrentEncoder);
      mCurrentEncoder = nullptr;
   }
   mPassTimer.release();
   if (mSurface)
   {
      wgpuSurfaceRelease(mSurface);
      mSurface = nullptr;
   }
   if (mDevice)
   {
      wgpuDeviceRelease(mDevice);
      mDevice = nullptr;
   }
   if (mAdapter)
   {
      wgpuAdapterRelease(mAdapter);
      mAdapter = nullptr;
   }
   if (mQueue)
   {
      wgpuQueueRelease(mQueue);
      mQueue = nullptr;
   }
   if (mInstance)
   {
      wgpuInstanceRelease(mInstance);
      mInstance = nullptr;
   }
   mOnComplete = nullptr;
}

bool WebGPUContext::initializeAsync(const char* selector, std::function<void(bool)> onComplete)
{
   if (!selector || !selector[0])
   {
      printf("WebGPUContext: ERROR - Canvas selector is empty\n");
      return false;
   }
   mCanvasSelector = selector;
   mOnComplete = onComplete;

   // 1. Instance
   WGPUInstanceDescriptor instanceDesc = {};
   mInstance = wgpuCreateInstance(&instanceDesc);
   // Synchronous failures only return false; onComplete is reserved for the async outcome.
   if (!mInstance)
   {
      printf("WebGPUContext: ERROR - Failed to create instance\n");
      return false;
   }
   printf("WebGPUContext: Instance created\n");

   // 2. Surface - use the Emscripten-specific surface source
   WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvasSource = {};
   canvasSource.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
   canvasSource.selector = WGPUStringView{ mCanvasSelector.c_str(), mCanvasSelector.size() };

   WGPUSurfaceDescriptor surfaceDesc = {};
   surfaceDesc.nextInChain = (WGPUChainedStruct*)&canvasSource;
   mSurface = wgpuInstanceCreateSurface(mInstance, &surfaceDesc);

   if (!mSurface)
   {
      std::cerr << "WebGPUContext: Failed to create surface for selector: ";
      if (selector)
         std::cerr << selector;
      std::cerr << std::endl;
      return false;
   }
   printf("WebGPUContext: Surface created for selector: %s\n", selector);

   // 3. Adapter request (asynchronous)
   requestAdapter(WGPUFeatureLevel_Core);
   printf("WebGPUContext: Adapter request submitted (async)\n");
   return true;
}

bool WebGPUContext::requestCompatibilityAdapter()
{
   if (mCompatibilityAdapter || !mInstance || mTearingDown)
      return false;
   mCompatibilityAdapter = true;
   requestAdapter(WGPUFeatureLevel_Compatibility);
   return true;
}

void WebGPUContext::requestAdapter(WGPUFeatureLevel featureLevel)
{
   WGPURequestAdapterOptions adapterOpts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
   adapterOpts.featureLevel = featureLevel;
   adapterOpts.compatibleSurface = mSurface;
   // The canvas only redraws when something changes (bespoke_render_if_needed), so the low-power
   // adapter is the default; high performance is opt-in (see setHighPerformance).
   adapterOpts.powerPreference = mHighPerformance ? WGPUPowerPreference_HighPerformance
                                                  : WGPUPowerPreference_LowPower;

   printf("WebGPUContext: Requesting adapter...\n");

   // Use new callback info structure
   WGPURequestAdapterCallbackInfo callbackInfo = {};
   callbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
   callbackInfo.callback = onAdapterRequest;
   callbackInfo.userdata1 = this;
   callbackInfo.userdata2 = nullptr;

   wgpuInstanceRequestAdapter(mInstance, &adapterOpts, callbackInfo);
}

void WebGPUContext::pushErrorScopes()
{
   if (!mDevice)
      return;
   wgpuDevicePushErrorScope(mDevice, WGPUErrorFilter_Validation);
   wgpuDevicePushErrorScope(mDevice, WGPUErrorFilter_Internal);
   wgpuDevicePushErrorScope(mDevice, WGPUErrorFilter_OutOfMemory);
}

void WebGPUContext::popErrorScopes(std::function<void(bool, const std::string&)> onComplete)
{
   if (!mDevice)
   {
      if (onComplete)
         onComplete(false, "no device");
      return;
   }
   // Heap-owned: the callbacks resolve after this frame returns (JS promises), and the
   // last one frees it. Pops run innermost first: OutOfMemory, Internal, Validation.
   auto* pending = new PendingErrorScopes();
   pending->remaining = 3;
   pending->onComplete = std::move(onComplete);
   for (int i = 0; i < 3; ++i)
   {
      WGPUPopErrorScopeCallbackInfo info = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
      info.mode = WGPUCallbackMode_AllowSpontaneous;
      info.callback = onPopErrorScope;
      info.userdata1 = pending;
      wgpuDevicePopErrorScope(mDevice, info);
   }
}

void WebGPUContext::processEvents()
{
   // Process pending WebGPU events.
   // On Emscripten, WebGPU callbacks (adapter/device requests) fire via browser
   // Promise resolution in the JS event loop — they do NOT require emscripten_sleep().
   // Using emscripten_sleep(0) here causes Asyncify reentrancy crashes when JS
   // calls bespoke_process_events() from multiple concurrent setInterval timers.
   // wgpuInstanceProcessEvents() is a safe, synchronous, non-Asyncify call.
   if (mInstance)
   {
      wgpuInstanceProcessEvents(mInstance);
   }
}

void WebGPUContext::onDeviceReady()
{
   printf("WebGPUContext: onDeviceReady\n");
   if (!mDevice)
   {
      printf("WebGPUContext: ERROR - Device is null in onDeviceReady\n");
      if (mOnComplete)
         mOnComplete(false);
      return;
   }

   printf("WebGPUContext: Getting device queue...\n");
   mQueue = wgpuDeviceGetQueue(mDevice);
   if (!mQueue)
   {
      printf("WebGPUContext: ERROR - Failed to get device queue\n");
      if (mOnComplete)
         mOnComplete(false);
      return;
   }

   // Error callback was already set in device descriptor

   if (mGpuProfilingRequested && wgpuDeviceHasFeature(mDevice, WGPUFeatureName_TimestampQuery))
      mPassTimer.create(mDevice);

   printf("WebGPUContext: Getting surface capabilities...\n");
   WGPUSurfaceCapabilities caps = {};
   const bool capsOk = wgpuSurfaceGetCapabilities(mSurface, mAdapter, &caps) == WGPUStatus_Success;
   if (!capsOk)
      printf("WebGPUContext: WARNING - wgpuSurfaceGetCapabilities failed, keeping format %d\n", (int)mFormat);
   mFormat = bespoke::wasm::chooseSurfaceFormat(capsOk, caps.formats, caps.formatCount, mFormat);
   // Every device can present rgba16float; extended tone mapping needs its range above 1.0.
   if (mColorMode == bespoke::wasm::CanvasColorMode::ExtendedP3)
      mFormat = WGPUTextureFormat_RGBA16Float;
   printf("WebGPUContext: Surface format: %d\n", (int)mFormat);
   if (capsOk)
      wgpuSurfaceCapabilitiesFreeMembers(caps);

   WGPULimits limits = WGPU_LIMITS_INIT;
   if (wgpuDeviceGetLimits(mDevice, &limits) == WGPUStatus_Success)
      mMaxTextureDimension = static_cast<int>(limits.maxTextureDimension2D);

   printf("WebGPUContext: Configuring surface...\n");
   configureSurface();

   printf("WebGPUContext: Device ready, initialization complete\n");
   if (mOnComplete)
      mOnComplete(true);
}

bespoke::wasm::GpuProfilingState WebGPUContext::gpuProfilingState() const
{
   using bespoke::wasm::GpuProfilingState;
   if (!mGpuProfilingRequested)
      return GpuProfilingState::Off;
   return mPassTimer.active() ? GpuProfilingState::Active : GpuProfilingState::Unsupported;
}

void WebGPUContext::assignAdapter(WGPUAdapter adapter)
{
   printf("WebGPUContext: assignAdapter called\n");
   mAdapter = adapter;
}

void WebGPUContext::assignDevice(WGPUDevice device)
{
   printf("WebGPUContext: assignDevice called\n");
   mDevice = device;
   onDeviceReady();
}

void WebGPUContext::notifyComplete(bool success)
{
   printf("WebGPUContext: notifyComplete success=%d\n", success ? 1 : 0);
   if (mOnComplete)
      mOnComplete(success);
}

// clang-format off
EM_JS(void, bespoke_js_on_device_lost, (), {
    if (typeof window !== 'undefined' && window['__bespoke_on_device_lost'])
        window['__bespoke_on_device_lost']();
});
// clang-format on

void WebGPUContext::notifyDeviceLost(const char* reason)
{
   mDeviceLost = true;
   bespoke_js_on_device_lost();
   (void)reason;
}

void WebGPUContext::resize(int pixelWidth, int pixelHeight)
{
   mRequestedWidth = pixelWidth;
   mRequestedHeight = pixelHeight;
   configureSurface();
}

void WebGPUContext::configureSurface()
{
   if (!mDevice || !mSurface)
      return;

   mWidth = bespoke::wasm::clampToTextureLimit(mRequestedWidth, mMaxTextureDimension);
   mHeight = bespoke::wasm::clampToTextureLimit(mRequestedHeight, mMaxTextureDimension);

   // Screenshots read the canvas (toDataURL in the rendering task), so the surface needs
   // no CopySrc. Opaque matches WebGL2 (alpha:false): the page never shows through.
   // Configuring also writes canvas.width/height, which are already this size.
   WGPUSurfaceConfiguration config = {};
   config.device = mDevice;
   config.format = mFormat;
   config.usage = WGPUTextureUsage_RenderAttachment;
   config.width = mWidth;
   config.height = mHeight;
   config.presentMode = WGPUPresentMode_Fifo;
   config.alphaMode = WGPUCompositeAlphaMode_Opaque;

   WGPUSurfaceColorManagement color = WGPU_SURFACE_COLOR_MANAGEMENT_INIT;
   if (mColorMode != bespoke::wasm::CanvasColorMode::Srgb)
   {
      color.colorSpace = WGPUPredefinedColorSpace_DisplayP3;
      color.toneMappingMode = mColorMode == bespoke::wasm::CanvasColorMode::ExtendedP3 ? WGPUToneMappingMode_Extended
                                                                                       : WGPUToneMappingMode_Standard;
      config.nextInChain = &color.chain;
   }

   wgpuSurfaceConfigure(mSurface, &config);
}

WGPURenderPassEncoder WebGPUContext::beginFrame()
{
   mPassTimer.beginFrame();
   if (!mSurface)
   {
      printf("WebGPUContext: ERROR - Surface is null in beginFrame\n");
      return nullptr;
   }

   if (!mDevice)
   {
      printf("WebGPUContext: ERROR - Device is null in beginFrame\n");
      return nullptr;
   }

   if (mDeviceLost)
      return nullptr;

   if (mNeedsReconfigure)
   {
      // A prior frame reported SuccessSuboptimal; configure the surface again
      // before requesting a new texture, per the WebGPU spec's guidance.
      mNeedsReconfigure = false;
      configureSurface();
   }

   WGPUSurfaceTexture surfaceTexture = WGPU_SURFACE_TEXTURE_INIT;
   wgpuSurfaceGetCurrentTexture(mSurface, &surfaceTexture);
   if (surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_Outdated ||
       surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_Lost)
   {
      // A stale swapchain does not heal by itself: configure it again and retry once.
      if (surfaceTexture.texture)
         wgpuTextureRelease(surfaceTexture.texture);
      configureSurface();
      surfaceTexture = WGPU_SURFACE_TEXTURE_INIT;
      wgpuSurfaceGetCurrentTexture(mSurface, &surfaceTexture);
   }

   const bool textureOk = (surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal ||
                           surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal);
   if (!textureOk || surfaceTexture.texture == nullptr)
   {
      if (surfaceTexture.texture)
         wgpuTextureRelease(surfaceTexture.texture);
      if (surfaceTexture.status != mLastSurfaceStatus)
         printf("WebGPUContext: WARNING - Failed to get surface texture, status=%d\n", (int)surfaceTexture.status);
      mLastSurfaceStatus = surfaceTexture.status;
      return nullptr;
   }
   mLastSurfaceStatus = surfaceTexture.status;

   if (surfaceTexture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
      mNeedsReconfigure = true;

   mCurrentSurfaceTexture = surfaceTexture.texture;

   WGPUTextureViewDescriptor viewDesc = {};
   viewDesc.format = mFormat;
   viewDesc.dimension = WGPUTextureViewDimension_2D;
   viewDesc.baseMipLevel = 0;
   viewDesc.mipLevelCount = 1;
   viewDesc.baseArrayLayer = 0;
   viewDesc.arrayLayerCount = 1;
   viewDesc.aspect = WGPUTextureAspect_All;

   mCurrentView = wgpuTextureCreateView(surfaceTexture.texture, &viewDesc);
   if (!mCurrentView)
   {
      printf("WebGPUContext: ERROR - Failed to create texture view\n");
      return nullptr;
   }

   WGPUCommandEncoderDescriptor encoderDesc = {};
   mCurrentEncoder = wgpuDeviceCreateCommandEncoder(mDevice, &encoderDesc);
   if (!mCurrentEncoder)
   {
      printf("WebGPUContext: ERROR - Failed to create command encoder\n");
      if (mCurrentView)
      {
         wgpuTextureViewRelease(mCurrentView);
         mCurrentView = nullptr;
      }
      return nullptr;
   }

   WGPURenderPassColorAttachment colorAttachment = {};
   colorAttachment.view = mCurrentView;
   colorAttachment.loadOp = WGPULoadOp_Clear;
   colorAttachment.storeOp = WGPUStoreOp_Store;
   using bespoke::wasm::kCanvasClearColor;
   colorAttachment.clearValue = { kCanvasClearColor[0], kCanvasClearColor[1], kCanvasClearColor[2], kCanvasClearColor[3] };
   colorAttachment.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;

   WGPURenderPassDescriptor passDesc = {};
   passDesc.colorAttachmentCount = 1;
   passDesc.colorAttachments = &colorAttachment;
   passDesc.timestampWrites = mPassTimer.writesFor(bespoke::wasm::GpuPass::Main2D);

   mCurrentPass = wgpuCommandEncoderBeginRenderPass(mCurrentEncoder, &passDesc);
   if (!mCurrentPass)
   {
      printf("WebGPUContext: ERROR - Failed to begin render pass\n");
   }

   return mCurrentPass;
}

void WebGPUContext::endFrame()
{
   if (mCurrentPass)
   {
      wgpuRenderPassEncoderEnd(mCurrentPass);
      wgpuRenderPassEncoderRelease(mCurrentPass);
      mCurrentPass = nullptr;
   }

   if (mCurrentEncoder)
   {
      // Last encoder of the frame: the analyzer's compute pass was submitted before it.
      mPassTimer.encodeResolve(mCurrentEncoder);
      WGPUCommandBufferDescriptor cmdBufDesc = {};
      WGPUCommandBuffer cmdBuf = wgpuCommandEncoderFinish(mCurrentEncoder, &cmdBufDesc);
      wgpuQueueSubmit(mQueue, 1, &cmdBuf);
      wgpuCommandBufferRelease(cmdBuf);
      wgpuCommandEncoderRelease(mCurrentEncoder);
      mCurrentEncoder = nullptr;
      mPassTimer.afterSubmit();
   }

   if (mCurrentView)
   {
      wgpuTextureViewRelease(mCurrentView);
      mCurrentView = nullptr;
   }

   if (mCurrentSurfaceTexture)
   {
      wgpuTextureRelease(mCurrentSurfaceTexture);
      mCurrentSurfaceTexture = nullptr;
   }
}
