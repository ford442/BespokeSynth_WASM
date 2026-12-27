/**
 * BespokeSynth WASM - C ABI of snapshots and the performance view: slots, pinned controls, canvas lock
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmBridge.h"
#include "BespokeWasm/WasmBridgeInternal.h"
#include "BespokeWasm/WasmJson.h"
#include "BespokeWasm/WasmRuntimeState.h"

#include <cmath>
#include <cstdio>
#include <emscripten.h>
#include <sstream>
#include <string>

using namespace bespoke::wasm;

namespace
{
   ModuleCanvas* canvas()
   {
      return runtimeState().canvas.get();
   }

   std::string quoted(const std::string& text)
   {
      return "\"" + json::escapeJson(text) + "\"";
   }

   std::string cssColor(const Color& color)
   {
      auto byte = [](float value)
      {
         return static_cast<unsigned>(std::lround(std::fmin(std::fmax(value, 0.0f), 1.0f) * 255.0f));
      };
      char text[8];
      std::snprintf(text, sizeof(text), "#%02x%02x%02x", byte(color.r), byte(color.g), byte(color.b));
      return text;
   }

   void appendScenes(std::ostringstream& out, int id, const ModuleCanvas::SceneInfo& info)
   {
      out << "{\"id\":" << id << ",\"active\":" << info.active << ",\"pending\":" << info.pending
          << ",\"progress\":" << info.progress << ",\"leftOut\":[";
      for (size_t i = 0; i < info.leftOut.size(); ++i)
         out << (i ? "," : "") << quoted(info.leftOut[i]);
      out << "],\"slots\":[";
      for (size_t i = 0; i < info.store.slots.size(); ++i)
      {
         const SceneSlot& slot = info.store.slots[i];
         out << (i ? "," : "") << "{\"filled\":" << (slot.filled ? "true" : "false") << ",\"name\":" << quoted(slot.name)
             << ",\"color\":\"" << cssColor(sceneColor(slot.color)) << "\",\"colorIndex\":" << slot.color
             << ",\"count\":" << slot.valueCount() << "}";
      }
      out << "]}";
   }
}

extern "C" {

EMSCRIPTEN_KEEPALIVE const char* bespoke_get_performance_json(void)
{
   std::string& buffer = runtimeState().liveJsonBuffer;
   auto* c = canvas();
   if (!c)
   {
      buffer = "{\"pins\":[],\"scenes\":[]}";
      return buffer.c_str();
   }
   std::ostringstream out;
   out << "{\"pins\":[";
   bool first = true;
   for (const PerformancePin& pin : c->pins())
   {
      out << (first ? "" : ",") << "{\"module\":" << pin.moduleId << ",\"control\":" << quoted(pin.control)
          << ",\"wide\":" << (pin.wide ? "true" : "false") << "}";
      first = false;
   }
   out << "],\"scenes\":[";
   first = true;
   for (const int id : c->moduleIdsOfType("snapshots"))
   {
      const auto info = c->sceneInfo(id);
      if (!info.valid)
         continue;
      out << (first ? "" : ",");
      appendScenes(out, id, info);
      first = false;
   }
   out << "]}";
   buffer = out.str();
   return buffer.c_str();
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_capture(int moduleId, int slot)
{
   auto* c = canvas();
   return c ? c->captureScene(moduleId, slot) : -1;
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_recall(int moduleId, int slot)
{
   auto* c = canvas();
   return c && c->recallScene(moduleId, slot) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_clear(int moduleId, int slot)
{
   auto* c = canvas();
   return c && c->clearScene(moduleId, slot) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_copy(int moduleId, int from, int to)
{
   auto* c = canvas();
   return c && c->copyScene(moduleId, from, to) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_set_name(int moduleId, int slot, const char* name)
{
   auto* c = canvas();
   return c && c->setSceneName(moduleId, slot, name ? name : "") ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_scene_set_color(int moduleId, int slot, int color)
{
   auto* c = canvas();
   return c && c->setSceneColor(moduleId, slot, color) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_set_pinned(int moduleId, const char* controlName, int pinned)
{
   auto* c = canvas();
   return c && c->setPinned(moduleId, controlName ? controlName : "", pinned != 0) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_move_pin(int from, int to)
{
   auto* c = canvas();
   return c && c->movePin(from, to) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int bespoke_set_pin_wide(int index, int wide)
{
   auto* c = canvas();
   return c && c->setPinWide(index, wide != 0) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void bespoke_set_canvas_locked(int locked)
{
   if (auto* c = canvas())
      c->setLocked(locked != 0);
}

} // extern "C"
