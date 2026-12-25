/**
 * BespokeSynth WASM - Unstable pitch adapter
 *
 * Bends each sounding note by its own slow Perlin noise: `amount` is the depth in
 * semitones, `warble` how fast it wanders and `noise` how rough it is. Notes pass through
 * with PitchBend events updated once per control period. Reference only:
 * Source/UnstablePitch.cpp is a drawable module and is not compiled.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AdapterStorage.h"
#include "BespokeWasm/NoteScheduling.h"
#include "PerlinNoise.h"

namespace bespoke
{
   namespace wasm
   {
      constexpr int kUnstablePitchVoices = 16;

      struct UnstablePitchParams
      {
         float amount = 0.2f; // semitones
         float warble = 0.1f;
         float noise = 0.0f;
         int moduleId = 0; // bindParams: each module wanders differently
      };

      struct UnstablePitchState
      {
         struct Key
         {
            bool sounding = false;
            int voice = 0;
            int channel = 0;
            int noteId = 0;
            float inputBend = 0.0f;
            float sentBend = 0.0f;
         };

         Key keys[128];
         int nextVoice = 0;
      };

      class UnstablePitchModuleAdapter : public AdapterStorage<UnstablePitchParams, UnstablePitchState>
      {
      public:
         const char* typeId() const override { return "unstablepitch"; }
         const char* displayName() const override { return "Unstable Pitch"; }
         ModuleCategory category() const override { return ModuleCategory::NoteEffect; }
         WasmAudioRole audioRole() const override { return WasmAudioRole::NoteProcessor; }
         // Input notes were snapped to the Scale on the way in.
         bool quantizesNotesToScale() const override { return false; }

         ParamTable paramTable() const override;
         std::span<const PortDescriptor> inputPorts() const override;
         std::span<const PortDescriptor> outputPorts() const override;
         void bindParams(int moduleId, const WasmStringMap& extras, void* params) const override;

         void processNotes(void* runtimeState,
                           const void* params,
                           const WasmNoteProcessBlock& block,
                           WasmNoteEvent* outNotes,
                           int maxNotes,
                           int& outCount) const override;
         void stopRuntimeState(void* runtimeState) const override;

      private:
         /** The bend of `voice` at `beat`, in semitones. */
         float wander(const UnstablePitchParams& params, int voice, double beat, float bpm) const;

         // Built once at registration; noise() only reads it (but is not declared const).
         mutable PerlinNoise mNoise;
      };
   } // namespace wasm
} // namespace bespoke
