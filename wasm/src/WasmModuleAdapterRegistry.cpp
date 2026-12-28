/**
 * BespokeSynth WASM - Module adapter registry
 *
 * Built-in adapters self-register via BESPOKE_REGISTER_MODULE in their translation units.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmModuleAdapter.h"
#include <algorithm>

namespace bespoke
{
   namespace wasm
   {
      WasmModuleAdapterRegistry& WasmModuleAdapterRegistry::instance()
      {
         static WasmModuleAdapterRegistry registry;
         return registry;
      }

      void WasmModuleAdapterRegistry::registerAdapter(std::unique_ptr<WasmModuleAdapter> adapter)
      {
         if (!adapter)
            return;
         const std::string_view typeId = adapter->typeId();
         if (mIndexByType.count(typeId))
            return;

         const int typeIndex = static_cast<int>(mAdapters.size());
         mTypes.push_back({ adapter->typeId(), adapter->displayName(), adapter->category() });
         mIndexByType.emplace(typeId, typeIndex);
         mAdapters.push_back(std::move(adapter));
      }

      const WasmModuleAdapter* WasmModuleAdapterRegistry::find(std::string_view type) const
      {
         return adapterAt(typeIndexFor(type));
      }

      const WasmModuleAdapter* WasmModuleAdapterRegistry::adapterAt(int typeIndex) const
      {
         if (typeIndex < 0 || typeIndex >= static_cast<int>(mAdapters.size()))
            return nullptr;
         return mAdapters[static_cast<size_t>(typeIndex)].get();
      }

      int WasmModuleAdapterRegistry::typeIndexFor(std::string_view type) const
      {
         auto it = mIndexByType.find(type);
         return it == mIndexByType.end() ? -1 : it->second;
      }

      std::vector<ModuleTypeInfo> WasmModuleAdapterRegistry::typesByCategory(ModuleCategory category) const
      {
         std::vector<ModuleTypeInfo> result;
         for (const auto& adapter : mAdapters)
         {
            if (!adapter || adapter->category() != category || adapter->isSingleton())
               continue;
            result.push_back({ adapter->typeId(), adapter->displayName(), adapter->category() });
         }
         return result;
      }

      std::vector<std::string> WasmModuleAdapterRegistry::serializableControlNames(std::string_view type) const
      {
         std::vector<std::string> names;
         if (const WasmModuleAdapter* adapter = find(type))
         {
            for (const auto& control : adapter->controlDescriptors())
               names.push_back(control.name);
         }
         return names;
      }

      std::vector<WasmControlDescriptor> WasmModuleAdapter::controlDescriptors() const
      {
         const ParamTable table = paramTable();
         std::vector<WasmControlDescriptor> descriptors;
         descriptors.reserve(table.size());
         for (const ParamDescriptor& param : table)
            descriptors.push_back({ param.name, param.defaultValue });
         return descriptors;
      }

      void WasmModuleAdapter::fillParams(int moduleId,
                                         const WasmControlMap& controls,
                                         const WasmStringMap& extras,
                                         void* dst) const
      {
         if (!dst || paramsSize() == 0)
            return;
         initParams(dst);
         for (const ParamDescriptor& param : paramTable())
         {
            if (param.isAudio())
               writeParam(dst, param, wasmControlValue(controls, param.name, param.defaultValue));
         }
         bindParams(moduleId, extras, dst);
         finalizeParams(dst);
      }

      bool appendAudioGraphNode(AudioGraphSnapshot& snapshot,
                                int moduleId,
                                const std::string& type,
                                bool enabled,
                                const WasmControlMap& controls,
                                const WasmStringMap& extras)
      {
         auto& registry = WasmModuleAdapterRegistry::instance();
         const WasmModuleAdapter* adapter = registry.find(type);
         if (!adapter)
            return false;

         AudioGraphNode node;
         node.id = moduleId;
         node.typeIndex = registry.typeIndexFor(type);
         node.enabled = enabled;

         const uint32_t size = static_cast<uint32_t>(adapter->paramsSize());
         const uint32_t offset = alignAudioGraphOffset(static_cast<uint32_t>(snapshot.paramArena.size()));
         if (size > 0)
         {
            snapshot.paramArena.resize(static_cast<size_t>(offset) + size, 0);
            adapter->fillParams(moduleId, controls, extras, snapshot.paramArena.data() + offset);
         }
         node.paramOffset = offset;
         node.paramSize = size;
         snapshot.nodes.push_back(node);
         return true;
      }

      namespace
      {
         /** Where the node's params hold its clip; null for a module that plays none. */
         const NoteClip** clipSlotOf(AudioGraphSnapshot& graph, const AudioGraphNode& node)
         {
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
            void* params = graph.paramsFor(node);
            return adapter && params ? adapter->clipSlot(params) : nullptr;
         }
      }

      void bindNoteClips(AudioGraphSnapshot& graph)
      {
         for (const AudioGraphNode& node : graph.nodes)
         {
            const NoteClip** slot = clipSlotOf(graph, node);
            if (!slot)
               continue;
            const auto entry = std::find_if(graph.noteClips.begin(), graph.noteClips.end(),
                                            [&node](const GraphNoteClip& clip)
                                            {
                                               return clip.moduleId == node.id;
                                            });
            *slot = entry != graph.noteClips.end() ? entry->clip.get() : nullptr;
         }
      }

      bool replaceNoteClip(AudioGraphSnapshot& graph, int moduleId, std::shared_ptr<const NoteClip> clip)
      {
         const auto& byModule = graph.processPlan.nodeIndexByModuleId;
         const int index = moduleId >= 0 && static_cast<size_t>(moduleId) < byModule.size()
                           ? byModule[static_cast<size_t>(moduleId)]
                           : -1;
         if (index < 0 || static_cast<size_t>(index) >= graph.nodes.size())
            return false;
         const NoteClip** slot = clipSlotOf(graph, graph.nodes[static_cast<size_t>(index)]);
         if (!slot)
            return false;
         *slot = clip.get();
         for (GraphNoteClip& entry : graph.noteClips)
         {
            if (entry.moduleId == moduleId)
            {
               entry.clip = std::move(clip);
               return true;
            }
         }
         graph.noteClips.push_back({ moduleId, std::move(clip) });
         return true;
      }

   } // namespace wasm
} // namespace bespoke
