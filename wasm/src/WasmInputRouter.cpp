#include "BespokeWasm/WasmInputRouter.h"

#include "BespokeWasm/WasmRuntimeState.h"

namespace bespoke::wasm
{
   namespace
   {
      constexpr int kKeySpace = 32;

      int mouseX = 0;
      int mouseY = 0;
      int activePointer = -1;

      void routeMouseDownWithModifiers(int x, int y, int button, int modifiers)
      {
         auto& state = runtimeState();
         mouseX = x;
         mouseY = y;
         if (state.canvas)
            state.canvas->onMouseDown(static_cast<float>(x), static_cast<float>(y), button, modifiers);
      }
   }

   void routeMouseMove(int x, int y)
   {
      auto& state = runtimeState();
      const int previousX = mouseX;
      const int previousY = mouseY;
      mouseX = x;
      mouseY = y;
      if (state.canvas)
         state.canvas->onMouseMove(static_cast<float>(x), static_cast<float>(y),
                                   static_cast<float>(previousX), static_cast<float>(previousY));
   }

   void routeMouseDown(int x, int y, int button)
   {
      routeMouseDownWithModifiers(x, y, button, 0);
   }

   void routePointerDown(int pointerId, int x, int y, int button, int modifiers)
   {
      if (activePointer >= 0 && activePointer != pointerId)
         return;
      activePointer = pointerId;
      routeMouseDownWithModifiers(x, y, button, modifiers);
   }

   void routePointerMove(int pointerId, int x, int y)
   {
      // Hover (no pointer down) still updates the cursor position for "/" spawn.
      if (activePointer >= 0 && activePointer != pointerId)
         return;
      routeMouseMove(x, y);
   }

   void routePointerUp(int pointerId, int x, int y, int button)
   {
      if (activePointer != pointerId)
         return;
      activePointer = -1;
      routeMouseUp(x, y, button);
   }

   void routePointerCancel(int pointerId)
   {
      if (activePointer != pointerId)
         return;
      activePointer = -1;
      auto& state = runtimeState();
      if (state.canvas)
         state.canvas->cancelPointerInteraction();
   }

   int activePointerId()
   {
      return activePointer;
   }

   void routeMouseUp(int x, int y, int button)
   {
      auto& state = runtimeState();
      if (state.canvas)
         state.canvas->onMouseUp(static_cast<float>(x), static_cast<float>(y), button);
   }

   void routeMouseWheel(float deltaX, float deltaY)
   {
      auto& state = runtimeState();
      if (state.canvas)
         state.canvas->onMouseWheel(deltaX, deltaY, static_cast<float>(mouseX), static_cast<float>(mouseY));
   }

   void routeKeyDown(int keyCode, int modifiers)
   {
      auto& state = runtimeState();
      if (!state.canvas)
         return;
      // The canvas handles Space itself (it toggles the transport).
      state.canvas->onKeyDown(keyCode, modifiers);
      // SDL2 only plays when it is the backend (open, and no worklet owns the device): follow the
      // transport the canvas just toggled.
      if (keyCode == kKeySpace && state.audioBackend && !state.externalAudioActive)
      {
         if (state.canvas->isTransportPlaying())
            state.audioBackend->start();
         else
            state.audioBackend->stop();
      }
   }

   void routeKeyUp(int keyCode, int modifiers)
   {
      // The canvas has no key-up handling; bespoke_key_up stays exported for the host.
      (void)keyCode;
      (void)modifiers;
   }
}
