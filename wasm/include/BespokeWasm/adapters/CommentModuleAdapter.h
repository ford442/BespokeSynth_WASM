/**
 * BespokeSynth WASM - Comment / label node adapter (UI only, no audio)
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
      class CommentModuleAdapter : public AdapterStorage<NoAdapterStorage>
      {
      public:
         const char* typeId() const override { return "comment"; }
         const char* displayName() const override { return "Comment"; }
         ModuleCategory category() const override { return ModuleCategory::Other; }

         ParamTable paramTable() const override { return {}; }
         std::unique_ptr<Module> createUiModule(int id) const override;
      };

   } // namespace wasm
} // namespace bespoke
