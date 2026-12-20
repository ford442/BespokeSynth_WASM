/**
 * BespokeSynth WASM - Module factory: the canvas UI of each registered adapter
 *
 * UI module only. Adapters (WasmModuleAdapterRegistry) are DSP: they never create a Module.
 * The factory looks a type id up in the UI factories (built-in ones in UiModuleFactories.cpp,
 * plus any registered at run time) and otherwise builds the SliderPanelModule generated
 * from the adapter's ParamDescriptors.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/Module.h"
#include "BespokeWasm/ModuleTypes.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace bespoke
{
   namespace wasm
   {

      using UiModuleFactoryFn = std::unique_ptr<Module> (*)(const WasmModuleAdapter& adapter, int id);

      struct UiModuleFactoryEntry
      {
         const char* type = "";
         UiModuleFactoryFn create = nullptr;
      };

      /** The custom canvas UIs of the built-in types (UiModuleFactories.cpp). */
      std::span<const UiModuleFactoryEntry> builtInUiFactories();

      /** The panel generated from `adapter`'s ParamDescriptors (labels, display, choices). */
      std::unique_ptr<Module> createGeneratedPanel(const WasmModuleAdapter& adapter, int id);

      class ModuleFactory
      {
      public:
         static ModuleFactory& instance();

         /** Null for a type no adapter is registered for. */
         std::unique_ptr<Module> createModule(std::string_view type, int id) const;
         /** Replaces the UI of `type` (tests, extension modules); null restores the generated panel. */
         void registerUi(std::string_view type, UiModuleFactoryFn create);
         /** True when `type` has a UI other than the generated panel. */
         bool hasCustomUi(std::string_view type) const;
         const std::vector<ModuleTypeInfo>& getRegisteredTypes() const;
         std::vector<ModuleTypeInfo> getTypesByCategory(ModuleCategory category) const;

      private:
         ModuleFactory();

         std::unordered_map<std::string, UiModuleFactoryFn> mFactories;
      };

   } // namespace wasm
} // namespace bespoke
