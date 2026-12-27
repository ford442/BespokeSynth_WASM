/**
 * BespokeSynth WASM - Snapshots adapter
 *
 * Slots of captured control values, recalled at once, on the next beat or bar, or as a morph. The
 * adapter only declares the controls and ports: the slots travel in the graph snapshot
 * (AudioGraphSnapshot::sceneBanks) and the engine recalls and morphs them (AudioGraphScenes.cpp).
 * Reference only: Source/Snapshots.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kScenePadCorners = 4;

      enum class SceneQuantize : int
      {
         Now = 0,
         Beat = 1,
         Bar = 2,
      };

      enum class MorphCurve : int
      {
         Linear = 0,
         EaseIn = 1,
         EaseOut = 2,
         Smooth = 3,
      };

      struct SnapshotsParams
      {
         int units = 0; // 0: ms, 1: beats
         float ms = 0.0f;
         float beats = 4.0f;
         int curve = 0; // MorphCurve
         float switchAt = 0.0f; // where in a morph choices and whole numbers change, 0..1
         int quantize = 0; // SceneQuantize
         float x = 0.5f;
         float y = 0.5f;
         bool pad = false;
         int corner[kScenePadCorners] = { 1, 2, 3, 4 }; // slots, from 1: bottom left, bottom right, top left, top right
         int midi = 0; // 0: off, 1: any channel, 2..17: channels 1..16
         int baseNote = 36; // the note of slot 1
      };

      /** What the engine reports to the panel (the module's Data tap). */
      struct SceneTapData
      {
         uint8_t active = 0; // slot last recalled, from 1; 0 for none
         uint8_t pending = 0; // slot waiting for its beat or bar, from 1
         uint8_t pad = 0; // the XY pad is in charge
         uint8_t reserved = 0;
         float progress = 0.0f; // of the morph to `active`, 0..1
         float x = 0.0f; // the pad position with its modulation cables applied
         float y = 0.0f;
      };
      static_assert(sizeof(SceneTapData) <= static_cast<size_t>(kTapDataBytes));

      class SnapshotsModuleAdapter : public AdapterStorage<SnapshotsParams>
      {
      public:
         const char* typeId() const override { return "snapshots"; }
         const char* displayName() const override { return "Snapshots"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::SceneController; }
         WasmTapKind tapKind() const override { return WasmTapKind::Data; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
      };

   } // namespace wasm
} // namespace bespoke
