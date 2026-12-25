/**
 * BespokeSynth WASM - Lissajous adapter
 *
 * An X/Y scope of what passes through. With `autocorrelation` (the desktop's mode) both axes
 * are the left channel, one of them 90 samples late, so mono signals draw shapes too.
 * Reference only: Source/Lissajous.cpp is a drawable module and is not compiled.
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
      struct LissajousParams
      {
         float scale = 1.0f;
         bool autocorrelation = true;
      };

      class LissajousModuleAdapter : public AdapterStorage<LissajousParams>
      {
      public:
         const char* typeId() const override { return "lissajous"; }
         const char* displayName() const override { return "Lissajous"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::AudioProcessor; }
         WasmTapKind tapKind() const override { return WasmTapKind::Audio; }

         ParamTable paramTable() const override;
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
