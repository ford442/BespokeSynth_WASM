#pragma once

#include <webgpu/webgpu.h>
#include "BespokeWasm/GpuContextUtils.h"
#include "BespokeWasm/GpuErrorCounter.h"
#include "BespokeWasm/GpuPassTimer.h"
#include <cstdint>
#include <string>

struct Uniforms
{
   float transform[6];
   float color[4];
};

#include <functional>

class WebGPUContext
{
public:
   WebGPUContext();
   ~WebGPUContext();

   // Start asynchronous initialization. The provided callback will be invoked
   // on completion with 'true' for success or 'false' for failure.
   bool initializeAsync(const char* selector, std::function<void(bool)> onComplete);
   // Adapter preference for initializeAsync: low power (the default) keeps a laptop's discrete GPU
   // asleep for a UI that mostly sits still; high performance is chosen on request (?gpu=high) or
   // by the host when measured frame times need it.
   void setHighPerformance(bool enabled) { mHighPerformance = enabled; }
   // ?gpuProfile=1: ask for timestamp-query (only if the adapter has it) and time the frame's passes.
   // Set before initializeAsync; a session without it never requests the feature.
   void setGpuProfiling(bool requested) { mGpuProfilingRequested = requested; }
   bool gpuProfilingRequested() const { return mGpuProfilingRequested; }
   bespoke::wasm::GpuProfilingState gpuProfilingState() const;
   bespoke::wasm::GpuPassTimer& passTimer() { return mPassTimer; }
   bool isInitialized() const { return mDevice != nullptr; }

   // Process pending WebGPU events (for async callbacks)
   void processEvents();

   // Helpers used by the WebGPU C callbacks (keeps internals private)
   void assignAdapter(WGPUAdapter adapter);
   void assignDevice(WGPUDevice device);
   void notifyComplete(bool success);

   // The size of the backing store in physical pixels, as the host set it on the canvas.
   // Configures the surface (before the device exists it is only remembered).
   void resize(int pixelWidth, int pixelHeight);
   int width() const { return mWidth; }
   int height() const { return mHeight; }
   /** Largest canvas side the device can present (0 before the device exists). */
   int maxCanvasSize() const { return mMaxTextureDimension; }

   // Canvas colour space (?color=p3|hdr). Set before initializeAsync.
   void setColorMode(bespoke::wasm::CanvasColorMode mode) { mColorMode = mode; }
   bespoke::wasm::CanvasColorMode colorMode() const { return mColorMode; }

   // Where no core adapter exists (older GPUs through OpenGL ES or D3D11), a compatibility one is
   // asked for once; false when that has been tried.
   bool requestCompatibilityAdapter();
   bool usesCompatibilityAdapter() const { return mCompatibilityAdapter; }
   // Whether the device can run the analyzer FFT and read its buffers in fragment shaders.
   void setGpuAnalyzerSupported(bool supported) { mGpuAnalyzerSupported = supported; }
   bool gpuAnalyzerSupported() const { return mGpuAnalyzerSupported; }
   // Whether vertex shaders can read storage buffers; quads and cables are drawn instanced otherwise.
   void setVertexFetchSupported(bool supported) { mVertexFetchSupported = supported; }
   bool vertexFetchSupported() const { return mVertexFetchSupported; }

   // Render Pass Management. Screenshots read the canvas itself (toDataURL in the
   // same task as the frame), so there is no GPU readback here.
   WGPURenderPassEncoder beginFrame();
   void endFrame();

   // Validation, Internal and OutOfMemory scopes around object creation (pipelines,
   // shader modules). popErrorScopes resolves asynchronously with ok=false and the
   // first error message if anything inside failed, so a bad WGSL edit fails init
   // instead of leaving a black canvas.
   struct PendingErrorScopes
   {
      int remaining = 0;
      bool failed = false;
      std::string message;
      std::function<void(bool, const std::string&)> onComplete;
   };
   void pushErrorScopes();
   void popErrorScopes(std::function<void(bool, const std::string&)> onComplete);

   WGPURenderPassEncoder getCurrentPass() const { return mCurrentPass; }
   WGPUDevice getDevice() const { return mDevice; }
   WGPUQueue getQueue() const { return mQueue; }
   WGPUTextureFormat getSwapChainFormat() const { return mFormat; }
   WGPUInstance getInstance() const { return mInstance; }

   // True once the device-lost callback has fired; callers should stop
   // issuing GPU commands and surface a recoverable error instead of
   // continuing to draw into an invalid device.
   bool isDeviceLost() const { return mDeviceLost; }
   // True while releaseGpuResources() runs; the device-lost callback it triggers is ignored.
   bool isTearingDown() const { return mTearingDown; }
   uint32_t getUncapturedErrorCount() const { return mUncapturedErrorCount.count(); }
   uintptr_t getErrorCallbackToken() const { return mUncapturedErrorCount.token(); }

   Uniforms mCurrentState;

   // Exposed so the WasmBridge callbacks (defined in the .cpp) can update
   // context state without befriending free functions.
   void notifyDeviceLost(const char* reason);

private:
   bool mHighPerformance = false;
   bool mGpuProfilingRequested = false;
   bespoke::wasm::GpuPassTimer mPassTimer;
   // Called when the device request completes successfully
   void onDeviceReady();

   // Release helpers
   void releaseGpuResources();
   void requestAdapter(WGPUFeatureLevel featureLevel);
   // Configure the surface at the size last passed to resize(), within the device's limit.
   void configureSurface();

   WGPUInstance mInstance = nullptr;
   WGPUAdapter mAdapter = nullptr;
   WGPUDevice mDevice = nullptr;
   WGPUQueue mQueue = nullptr;
   WGPUSurface mSurface = nullptr;
   WGPUTextureFormat mFormat = WGPUTextureFormat_BGRA8Unorm;
   bespoke::wasm::CanvasColorMode mColorMode = bespoke::wasm::CanvasColorMode::Srgb;
   bool mCompatibilityAdapter = false;
   bool mGpuAnalyzerSupported = true;
   bool mVertexFetchSupported = true;
   bool mDeviceLost = false;
   bool mTearingDown = false;
   GpuErrorCounter mUncapturedErrorCount;
   std::string mCanvasSelector;
   WGPUSurfaceGetCurrentTextureStatus mLastSurfaceStatus = WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal;
   // Set when wgpuSurfaceGetCurrentTexture() reports SuccessSuboptimal (canvas
   // size/format no longer matches the configured surface); reconfigure at the
   // start of the next frame rather than mid-frame, per the WebGPU spec.
   bool mNeedsReconfigure = false;
   std::function<void(bool)> mOnComplete;

   // Current frame state
   WGPUCommandEncoder mCurrentEncoder = nullptr;
   WGPUTexture mCurrentSurfaceTexture = nullptr;
   WGPUTextureView mCurrentView = nullptr;
   WGPURenderPassEncoder mCurrentPass = nullptr;

   // The configured surface, in physical pixels.
   int mWidth = 0;
   int mHeight = 0;
   int mRequestedWidth = 800;
   int mRequestedHeight = 600;
   int mMaxTextureDimension = 0;
};
