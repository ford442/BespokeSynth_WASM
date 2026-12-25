/**
 * BespokeSynth WASM - Velocity scaler adapter
 *
 * Multiplies note-on velocity by `scale`, kept within 1/127..1. Reference only:
 * Source/VelocityScaler.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/NoteTransformAdapter.h"

namespace bespoke
{
   namespace wasm
   {
      struct VelocityScalerParams
      {
         float scale = 1.0f;
      };

      class VelocityScalerModuleAdapter : public NoteTransformAdapter<VelocityScalerModuleAdapter, VelocityScalerParams>
      {
      public:
         const char* typeId() const override { return "velocityscaler"; }
         const char* displayName() const override { return "Velocity Scaler"; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;

         bool transformNoteOn(NoAdapterStorage& extra,
                              const VelocityScalerParams& params,
                              const WasmNoteProcessBlock& block,
                              const WasmNoteEvent& in,
                              int& pitch,
                              float& velocity) const;
      };
   } // namespace wasm
} // namespace bespoke
