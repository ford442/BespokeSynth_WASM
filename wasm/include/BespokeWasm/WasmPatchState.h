/**
 * BespokeSynth WASM - Patch state JSON serialization
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cstddef>

#include "BespokeWasm/ModuleCanvas.h"
#include <string>

namespace bespoke
{
   namespace wasm
   {
      constexpr int kPatchSchemaVersionV1 = 1;
      constexpr int kPatchSchemaVersion = 5;
      /** A module's user title (optional "title" key; longer ones are cut on load). */
      constexpr size_t kMaxModuleTitleLength = 64;

      /** Cuts `text` to at most `maxBytes` without splitting a UTF-8 sequence. */
      inline void truncateUtf8(std::string& text, size_t maxBytes)
      {
         if (text.size() <= maxBytes)
            return;
         size_t end = maxBytes;
         // Step back over continuation bytes to the start of the sequence that crosses the cut.
         while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
            --end;
         text.resize(end);
      }

      std::string serializePatchState(const ModuleCanvas::StateSnapshot& snapshot, int viewMode);
      bool deserializePatchState(const std::string& json,
                                 ModuleCanvas::StateSnapshot& snapshot,
                                 int& viewMode,
                                 std::string& error);
      void migratePatchState(ModuleCanvas::StateSnapshot& snapshot);
      void seedDefaultMidiCcBindings(ModuleCanvas::StateSnapshot& snapshot);
   } // namespace wasm
} // namespace bespoke
