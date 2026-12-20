/**
 * BespokeSynth WASM - Module factory: the canvas UI of each registered adapter
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleFactory.h"
#include "BespokeWasm/SliderPanelModule.h"

namespace bespoke
{
   namespace wasm
   {
      std::unique_ptr<Module> createGeneratedPanel(const WasmModuleAdapter& adapter, int id)
      {
         return std::make_unique<SliderPanelModule>(id, adapter.typeId(), adapter.displayName(), adapter.category(),
                                                    slidersFromParams(adapter.paramTable()));
      }

      ModuleFactory& ModuleFactory::instance()
      {
         static ModuleFactory factory;
         return factory;
      }

      ModuleFactory::ModuleFactory()
      {
         for (const UiModuleFactoryEntry& entry : builtInUiFactories())
            mFactories.emplace(entry.type, entry.create);
      }

      std::unique_ptr<Module> ModuleFactory::createModule(std::string_view type, int id) const
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(type);
         if (!adapter)
            return nullptr;
         auto it = mFactories.find(std::string(type));
         if (it != mFactories.end() && it->second)
            return it->second(*adapter, id);
         return createGeneratedPanel(*adapter, id);
      }

      void ModuleFactory::registerUi(std::string_view type, UiModuleFactoryFn create)
      {
         if (create)
            mFactories[std::string(type)] = create;
         else
            mFactories.erase(std::string(type));
      }

      bool ModuleFactory::hasCustomUi(std::string_view type) const
      {
         return mFactories.count(std::string(type)) != 0;
      }

      const std::vector<ModuleTypeInfo>& ModuleFactory::getRegisteredTypes() const
      {
         return WasmModuleAdapterRegistry::instance().registeredTypes();
      }

      std::vector<ModuleTypeInfo> ModuleFactory::getTypesByCategory(ModuleCategory category) const
      {
         return WasmModuleAdapterRegistry::instance().typesByCategory(category);
      }
   }
}
