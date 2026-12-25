/**
 * BespokeSynth WASM - Deterministic offline graph render
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphTypes.h"
#include <cstdint>
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      bool renderGraphOffline(const AudioGraphSnapshot& graph,
                              double seconds,
                              int sampleRate,
                              int bitsPerSample,
                              std::vector<uint8_t>& wavOut,
                              std::string& error);

      /**
       * `performance`: notes and expression to play into the graph, in time order, with timestamps
       * in seconds from the start of the render. They land on the frames a live host's would.
       */
      bool renderGraphOfflinePcm(const AudioGraphSnapshot& graph,
                                 double seconds,
                                 int sampleRate,
                                 std::vector<float>& interleavedStereo,
                                 std::string& error,
                                 const std::vector<AudioGraphEngine::NoteMessage>& performance = {});

   } // namespace wasm
} // namespace bespoke
