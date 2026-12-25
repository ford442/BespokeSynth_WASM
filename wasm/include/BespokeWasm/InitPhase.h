#pragma once

#include "BespokeWasm/Renderer2D.h"

namespace bespoke::wasm
{
   enum class InitPhase
   {
      NotStarted,
      ContextRequested,
      ContextReady,
      RendererReady,
      AudioReady,
      FullyInitialized,
      Failed
   };

   // Preserve the public bespoke_get_init_state values used by existing hosts.
   inline int legacyInitState(InitPhase phase, RendererBackendType backend)
   {
      switch (phase)
      {
         case InitPhase::NotStarted: return 0;
         case InitPhase::ContextRequested: return backend == RendererBackendType::WebGL2 ? 6 : 1;
         case InitPhase::ContextReady: return backend == RendererBackendType::WebGL2 ? 7 : 2;
         case InitPhase::RendererReady: return 3;
         case InitPhase::AudioReady: return 4;
         case InitPhase::FullyInitialized: return 5;
         case InitPhase::Failed: return -1;
      }
      return -1;
   }
}
