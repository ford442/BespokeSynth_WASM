/**
 * BespokeSynth WASM - Module canvas shared types (ports and cables as the canvas draws them)
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/PortTypes.h"
#include "BespokeWasm/Renderer2D.h"
#include "BespokeWasm/WasmParams.h"
#include <string>
#include <vector>

namespace bespoke
{
   namespace wasm
   {

      struct Port
      {
         std::string name;
         PortType type;
         bool isOutput;
         float x, y;

         Port(const std::string& name, PortType type, bool isOutput)
         : name(name)
         , type(type)
         , isOutput(isOutput)
         , x(0)
         , y(0)
         {
         }
      };

      struct Connection
      {
         int sourceModuleId;
         int sourcePortIndex;
         int destModuleId;
         /** An input port, or a control: paramPort(id) (WasmParams.h). */
         int destPortIndex;
         Color color;
         /** A cable onto a control: depth (fraction of its range, -1..1), polarity and curve. */
         float modDepth = 0.0f;
         bool modBipolar = true;
         ModCurve modCurve = ModCurve::Linear;
         /** Closes a loop, so the engine delays it one 128-frame quantum. Set at every publish; not saved. */
         bool feedback = false;

         Connection()
         : sourceModuleId(-1)
         , sourcePortIndex(0)
         , destModuleId(-1)
         , destPortIndex(0)
         {
         }
      };

   } // namespace wasm
} // namespace bespoke
