/**
 * BespokeSynth WASM - Spectral Display adapter implementation
 */

#include "BespokeWasm/adapters/SpectralDisplayModuleAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr PortDescriptor kInputs[] = { { PortType::Audio, "In" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
      }

      std::span<const PortDescriptor> SpectralDisplayModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> SpectralDisplayModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void SpectralDisplayModuleAdapter::processAudio(void* runtimeState,
                                                      const void* paramsPtr,
                                                      float* const* channels,
                                                      const WasmAudioProcessContext& context) const
      {
         (void)runtimeState;
         (void)paramsPtr;
         (void)channels;
         (void)context;
      }

      BESPOKE_REGISTER_MODULE(SpectralDisplayModuleAdapter);
   } // namespace wasm
} // namespace bespoke
