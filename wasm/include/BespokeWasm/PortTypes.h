/**
 * BespokeSynth WASM - Module categories, port types and audio roles
 *
 * Shared by the DSP side (adapters, plan, engine) and the canvas. No renderer types here:
 * the AudioWorklet engine includes this without any UI header.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <string>

namespace bespoke
{
   namespace wasm
   {

      enum class ModuleCategory
      {
         Instrument,
         NoteEffect,
         Synth,
         AudioEffect,
         Modulator,
         Pulse,
         Other
      };

      enum class PortType
      {
         Audio,
         Note,
         Pulse,
         Modulation
      };

      enum class WasmAudioRole
      {
         None,
         AudioSource,
         AudioProcessor,
         ModulationSource,
         NoteSource,
         PulseSource,
         Sink,
         /** Consumes Note and emits Note in the same block (chorder, arp, filter, router). */
         NoteProcessor,
         /**
          * Recalls and morphs other modules' controls (snapshots). Not a step: the engine reads its
          * Note and Pulse cables before the other emitters run (AudioGraphScenes.cpp).
          */
         SceneController
      };

      struct ModuleTypeInfo
      {
         std::string type;
         std::string displayName;
         ModuleCategory category;
      };

   } // namespace wasm
} // namespace bespoke
