/**
 * BespokeSynth WASM - Spectral display adapter
 *
 * A live spectrum of what passes through. Reference only: Source/SpectralDisplay.cpp is a
 * drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include <cstddef>

namespace bespoke
{
   namespace wasm
   {
      class SpectralDisplayModuleAdapter : public AdapterStorage<NoAdapterStorage>
      {
      public:
         const char* typeId() const override { return "spectraldisplay"; }
         const char* displayName() const override { return "Spectral Display"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioProcessor; }
         WasmTapKind tapKind() const override { return WasmTapKind::Audio; }

         ParamTable paramTable() const override { return {}; }
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         // The audio passes through untouched; the panel draws from the module's tap.
         void processAudio(void* runtimeState,
                           const void* params,
                           float* const* channels,
                           const WasmAudioProcessContext& context) const override;
      };
   } // namespace wasm
} // namespace bespoke
