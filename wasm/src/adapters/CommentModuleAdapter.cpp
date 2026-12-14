/**
 * BespokeSynth WASM - Comment / label node adapter
 */

#include "BespokeWasm/adapters/CommentModuleAdapter.h"
#include "BespokeWasm/modules/WasmModules.h"

namespace bespoke
{
   namespace wasm
   {
      std::unique_ptr<Module> CommentModuleAdapter::createUiModule(int id) const
      {
         return std::make_unique<CommentModule>(id);
      }

      BESPOKE_REGISTER_MODULE(CommentModuleAdapter);

   } // namespace wasm
} // namespace bespoke
