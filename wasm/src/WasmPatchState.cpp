/**
 * BespokeSynth WASM - Patch state JSON serialization
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/WasmPatchState.h"
#include "BespokeWasm/WasmJson.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/MidiMap.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>

namespace bespoke
{
   namespace wasm
   {
      using namespace json;

      namespace
      {
         /** Appends `"name": value` pairs without ever writing inf or nan. */
         void appendFloat(std::string& out, float value, float fallback = 0.0f)
         {
            appendNumber(out, static_cast<double>(value), 6, static_cast<double>(fallback));
         }

         void appendInt(std::string& out, int value)
         {
            out += std::to_string(value);
         }

         const WasmModuleAdapter* adapterOfModule(const ModuleCanvas::StateSnapshot& snapshot, int moduleId)
         {
            for (const auto& module : snapshot.modules)
            {
               if (module.id == moduleId)
                  return WasmModuleAdapterRegistry::instance().find(module.type);
            }
            return nullptr;
         }

         std::string paramNameFor(const ModuleCanvas::StateSnapshot& snapshot, int moduleId, ParamId id)
         {
            const WasmModuleAdapter* adapter = adapterOfModule(snapshot, moduleId);
            const ParamTable table = adapter ? adapter->paramTable() : ParamTable{};
            return id < table.size() ? table[id].name : "";
         }

         int paramPortFor(const ModuleCanvas::StateSnapshot& snapshot, int moduleId, const std::string& name)
         {
            const WasmModuleAdapter* adapter = adapterOfModule(snapshot, moduleId);
            const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), name) : nullptr;
            return param ? paramPort(param->id) : -1;
         }

         /** A cable without "bipolar" takes its source's polarity (PortDescriptor::unipolar). */
         bool defaultBipolarFor(const ModuleCanvas::StateSnapshot& snapshot, const ModuleCanvas::StateConnection& conn)
         {
            const WasmModuleAdapter* adapter = adapterOfModule(snapshot, conn.sourceModuleId);
            const auto outputs = adapter ? adapter->outputPorts() : std::span<const PortDescriptor>{};
            return conn.sourcePortIndex < 0 || conn.sourcePortIndex >= static_cast<int>(outputs.size()) ||
                   !outputs[static_cast<size_t>(conn.sourcePortIndex)].unipolar;
         }
      }

      std::string serializePatchState(const ModuleCanvas::StateSnapshot& snapshot, int viewMode)
      {
         std::string out;
         out.reserve(1024 + snapshot.modules.size() * 256);
         out += "{\n";
         out += "  \"filetype\": \"bespokesynth\",\n";
         out += "  \"format\": \"bespokesynth-wasm-state\",\n";
         out += "  \"version\": ";
         appendInt(out, snapshot.schemaVersion);
         out += ",\n";
         out += "  \"wasm\": {\n";
         out += "    \"view_mode\": ";
         appendInt(out, viewMode);
         out += ",\n";
         out += "    \"canvas\": { \"offset_x\": ";
         appendFloat(out, snapshot.offsetX);
         out += ", \"offset_y\": ";
         appendFloat(out, snapshot.offsetY);
         out += ", \"scale\": ";
         appendFloat(out, snapshot.scale, 1.0f);
         out += " }\n";
         out += "  },\n";
         out += "  \"transport\": { \"bpm\": ";
         appendFloat(out, snapshot.transportBPM, 120.0f);
         out += ", \"playing\": ";
         out += snapshot.transportPlaying ? "true" : "false";
         out += " },\n";
         out += "  \"modules\": [\n";
         for (size_t i = 0; i < snapshot.modules.size(); ++i)
         {
            const auto& module = snapshot.modules[i];
            out += "    {\n";
            out += "      \"id\": ";
            appendInt(out, module.id);
            out += ",\n";
            out += "      \"type\": \"" + escapeJson(module.type) + "\",\n";
            out += "      \"name\": \"" + escapeJson(module.type) + "\",\n";
            if (!module.title.empty())
               out += "      \"title\": \"" + escapeJson(module.title) + "\",\n";
            out += "      \"position\": { \"x\": ";
            appendFloat(out, module.x);
            out += ", \"y\": ";
            appendFloat(out, module.y);
            out += " },\n";
            out += "      \"minimized\": ";
            out += module.minimized ? "true" : "false";
            out += ",\n";
            out += "      \"enabled\": ";
            out += module.enabled ? "true" : "false";
            out += ",\n";
            out += "      \"controls\": {";
            size_t controlIndex = 0;
            for (const auto& [name, value] : module.controls)
            {
               // A non-finite control has no JSON form. Leaving it out lets the loader fill in the
               // descriptor default (migratePatchState), which is what a reload should show.
               if (!std::isfinite(value))
                  continue;
               out += controlIndex++ == 0 ? " " : ", ";
               out += "\"" + escapeJson(name) + "\": ";
               appendFloat(out, value);
            }
            out += controlIndex == 0 ? "" : " ";
            out += "}";
            if (!module.extras.empty())
            {
               out += ",\n      \"extras\": {";
               size_t extraIndex = 0;
               for (const auto& [name, value] : module.extras)
               {
                  out += extraIndex++ == 0 ? " " : ", ";
                  out += "\"" + escapeJson(name) + "\": \"" + escapeJson(value) + "\"";
               }
               out += " }";
            }
            out += "\n";
            out += "    }";
            out += i + 1 < snapshot.modules.size() ? "," : "";
            out += "\n";
         }
         out += "  ],\n";
         out += "  \"connections\": [\n";
         for (size_t i = 0; i < snapshot.connections.size(); ++i)
         {
            const auto& conn = snapshot.connections[i];
            const std::string source = std::to_string(conn.sourceModuleId);
            const std::string sourcePort = std::to_string(conn.sourcePortIndex);
            const std::string dest = std::to_string(conn.destModuleId);
            const std::string destPort = std::to_string(conn.destPortIndex);
            out += "    { \"source\": { \"module\": " + source + ", \"port\": " + sourcePort +
                   " }, \"destination\": { \"module\": " + dest + ", \"port\": " + destPort +
                   " }, \"source_module_id\": " + source + ", \"source_port_index\": " + sourcePort +
                   ", \"dest_module_id\": " + dest + ", \"dest_port_index\": " + destPort;
            if (isParamPort(conn.destPortIndex))
            {
               // A modulation cable onto a control: named, so it survives a param table reorder in a fork.
               const std::string param = paramNameFor(snapshot, conn.destModuleId, paramIdOfPort(conn.destPortIndex));
               if (!param.empty())
                  out += ", \"param\": \"" + escapeJson(param) + "\"";
               out += ", \"depth\": ";
               appendFloat(out, conn.modDepth);
               out += std::string(", \"bipolar\": ") + (conn.modBipolar ? "true" : "false");
               if (conn.modCurve != ModCurve::Linear)
                  out += std::string(", \"curve\": \"") + modCurveName(conn.modCurve) + "\"";
            }
            out += " }";
            out += i + 1 < snapshot.connections.size() ? "," : "";
            out += "\n";
         }
         out += "  ],\n";
         if (!snapshot.pins.empty())
         {
            out += "  \"performance\": { \"pins\": [\n";
            for (size_t i = 0; i < snapshot.pins.size(); ++i)
            {
               const PerformancePin& pin = snapshot.pins[i];
               out += "    { \"module\": " + std::to_string(pin.moduleId) + ", \"control\": \"" + escapeJson(pin.control) +
                      "\", \"wide\": " + (pin.wide ? "true" : "false") + " }";
               out += i + 1 < snapshot.pins.size() ? ",\n" : "\n";
            }
            out += "  ] },\n";
         }
         out += "  \"midi\": {\n";
         out += "    \"note_channel\": ";
         appendInt(out, snapshot.midiNoteChannel);
         out += ",\n";
         out += "    \"cc\": [\n";
         for (size_t i = 0; i < snapshot.midiCcMap.size(); ++i)
         {
            const auto& binding = snapshot.midiCcMap[i];
            out += "      { \"channel\": " + std::to_string(binding.channel) + ", \"cc\": " + std::to_string(binding.cc) +
                   ", \"module_id\": " + std::to_string(binding.moduleId) + ", \"control\": \"" +
                   escapeJson(binding.controlName) + "\", \"min\": ";
            appendFloat(out, binding.min);
            out += ", \"max\": ";
            appendFloat(out, binding.max, 1.0f);
            out += " }";
            out += i + 1 < snapshot.midiCcMap.size() ? "," : "";
            out += "\n";
         }
         out += "    ]\n";
         out += "  }\n";
         out += "}\n";
         return out;
      }

      bool deserializePatchState(const std::string& json,
                                 ModuleCanvas::StateSnapshot& snapshot,
                                 int& viewMode,
                                 std::string& error)
      {
         JsonValue root;
         JsonParser parser(json);
         if (!parser.parse(root, error))
            return false;
         if (root.type != JsonValue::Type::Object)
         {
            error = "Patch state root must be a JSON object";
            return false;
         }

         ModuleCanvas::StateSnapshot parsed;
         parsed.schemaVersion = intOr(root.get("version"), 1);

         const JsonValue* wasm = root.get("wasm");
         viewMode = intOr(objectChild(wasm, "view_mode"), viewMode);
         const JsonValue* canvas = objectChild(wasm, "canvas");
         parsed.offsetX = floatOr(objectChild(canvas, "offset_x"), 0.0);
         parsed.offsetY = floatOr(objectChild(canvas, "offset_y"), 0.0);
         parsed.scale = floatOr(objectChild(canvas, "scale"), 1.0);

         const JsonValue* transport = root.get("transport");
         parsed.transportBPM = floatOr(objectChild(transport, "bpm"), 120.0);
         parsed.transportPlaying = boolOr(objectChild(transport, "playing"), false);

         const JsonValue* modules = root.get("modules");
         if (!modules || modules->type != JsonValue::Type::Array)
         {
            error = "Patch state missing modules array";
            return false;
         }

         for (const auto& moduleValue : modules->arrayValue)
         {
            if (moduleValue.type != JsonValue::Type::Object)
               continue;

            ModuleCanvas::StateModule module;
            module.id = intOr(moduleValue.get("id"), -1);
            module.type = stringOr(moduleValue.get("type"), "");
            const JsonValue* position = moduleValue.get("position");
            module.x = floatOr(objectChild(position, "x"), 0.0);
            module.y = floatOr(objectChild(position, "y"), 0.0);
            module.minimized = boolOr(moduleValue.get("minimized"), false);
            module.enabled = boolOr(moduleValue.get("enabled"), true);
            module.title = stringOr(moduleValue.get("title"), "");
            truncateUtf8(module.title, kMaxModuleTitleLength);

            const JsonValue* controls = moduleValue.get("controls");
            if (controls && controls->type == JsonValue::Type::Object)
            {
               for (const auto& [name, value] : controls->objectValue)
               {
                  if (value.type == JsonValue::Type::Number)
                     module.controls[name] = saturateToFloat(value.numberValue);
               }
            }

            const JsonValue* extras = moduleValue.get("extras");
            if (extras && extras->type == JsonValue::Type::Object)
            {
               for (const auto& [name, value] : extras->objectValue)
               {
                  if (value.type == JsonValue::Type::String)
                     module.extras[name] = value.stringValue;
               }
            }

            if (module.id >= 0 && !module.type.empty())
               parsed.modules.push_back(module);
         }

         const JsonValue* connections = root.get("connections");
         if (connections && connections->type == JsonValue::Type::Array)
         {
            for (const auto& connValue : connections->arrayValue)
            {
               if (connValue.type != JsonValue::Type::Object)
                  continue;

               ModuleCanvas::StateConnection conn;
               conn.sourceModuleId = nestedIntOr(connValue, "source", "module", "source_module_id", -1);
               conn.sourcePortIndex = nestedIntOr(connValue, "source", "port", "source_port_index", 0);
               conn.destModuleId = nestedIntOr(connValue, "destination", "module", "dest_module_id", -1);
               conn.destPortIndex = nestedIntOr(connValue, "destination", "port", "dest_port_index", 0);
               const JsonValue* param = connValue.get("param");
               if (param && param->type == JsonValue::Type::String)
               {
                  // The name wins over the port number when this build knows the control.
                  const int port = paramPortFor(parsed, conn.destModuleId, param->stringValue);
                  if (port >= 0)
                     conn.destPortIndex = port;
               }
               if (isParamPort(conn.destPortIndex))
               {
                  const double depth = floatOr(connValue.get("depth"), kDefaultModDepth);
                  conn.modDepth = std::isfinite(depth) ? static_cast<float>(std::clamp(depth, -1.0, 1.0)) : kDefaultModDepth;
                  conn.modBipolar = boolOr(connValue.get("bipolar"), defaultBipolarFor(parsed, conn));
                  const std::string curve = stringOr(connValue.get("curve"), "");
                  for (int c = 0; c < kModCurveCount; ++c)
                  {
                     if (curve == modCurveName(static_cast<ModCurve>(c)))
                        conn.modCurve = static_cast<ModCurve>(c);
                  }
               }
               if (conn.sourceModuleId >= 0 && conn.destModuleId >= 0)
                  parsed.connections.push_back(conn);
            }
         }

         const JsonValue* pins = objectChild(root.get("performance"), "pins");
         if (pins && pins->type == JsonValue::Type::Array)
         {
            for (const auto& pinValue : pins->arrayValue)
            {
               if (pinValue.type != JsonValue::Type::Object)
                  continue;
               PerformancePin pin;
               pin.moduleId = intOr(pinValue.get("module"), -1);
               pin.control = stringOr(pinValue.get("control"), "");
               pin.wide = boolOr(pinValue.get("wide"), false);
               if (pin.moduleId >= 0 && !pin.control.empty())
                  parsed.pins.push_back(std::move(pin));
            }
         }

         const JsonValue* midi = root.get("midi");
         if (midi && midi->type == JsonValue::Type::Object)
         {
            parsed.midiNoteChannel = intOr(midi->get("note_channel"), -1);
            const JsonValue* ccList = midi->get("cc");
            if (ccList && ccList->type == JsonValue::Type::Array)
            {
               for (const auto& bindingValue : ccList->arrayValue)
               {
                  if (bindingValue.type != JsonValue::Type::Object)
                     continue;
                  MidiCcBinding binding;
                  binding.channel = intOr(bindingValue.get("channel"), -1);
                  binding.cc = intOr(bindingValue.get("cc"), 0);
                  binding.moduleId = intOr(bindingValue.get("module_id"), -1);
                  binding.controlName = stringOr(bindingValue.get("control"), "");
                  binding.min = floatOr(bindingValue.get("min"), 0.0);
                  binding.max = floatOr(bindingValue.get("max"), 1.0);
                  if (binding.cc >= 0 && binding.moduleId >= 0 && !binding.controlName.empty())
                     parsed.midiCcMap.push_back(std::move(binding));
               }
            }
         }

         snapshot = std::move(parsed);
         migratePatchState(snapshot);
         return true;
      }

      void seedDefaultMidiCcBindings(ModuleCanvas::StateSnapshot& snapshot)
      {
         auto findType = [&snapshot](const char* type) -> int
         {
            for (const auto& module : snapshot.modules)
            {
               if (module.type == type)
                  return module.id;
            }
            return -1;
         };

         snapshot.midiCcMap.clear();
         const int gain = findType("gain");
         if (gain >= 0)
            snapshot.midiCcMap.push_back({ -1, 7, gain, "gain", 0.0f, 1.0f });
         const int filter = findType("filter");
         if (filter >= 0)
            snapshot.midiCcMap.push_back({ -1, 74, filter, "cutoff", 20.0f, 20000.0f });
         const int lfo = findType("lfo");
         if (lfo >= 0)
            snapshot.midiCcMap.push_back({ -1, 1, lfo, "depth", 0.0f, 1.0f });
      }

      void migratePatchState(ModuleCanvas::StateSnapshot& snapshot)
      {
         // v5 turned the Output DC blocker on by default; older patches keep their exact sound.
         if (snapshot.schemaVersion < 5)
         {
            for (auto& module : snapshot.modules)
            {
               if (module.type == "output" && module.controls.find("dcblock") == module.controls.end())
                  module.controls["dcblock"] = 0.0f;
            }
         }
         // Additive controls (mixer pan1..4, output limit, chorus width) need no schema bump:
         // any control a saved patch lacks takes its descriptor default, even on current-version patches.
         auto& registry = WasmModuleAdapterRegistry::instance();
         for (auto& module : snapshot.modules)
         {
            const WasmModuleAdapter* adapter = registry.find(module.type);
            if (!adapter)
               continue;
            for (const auto& control : adapter->controlDescriptors())
            {
               if (module.controls.find(control.name) == module.controls.end())
                  module.controls[control.name] = control.defaultValue;
            }
         }
         if (snapshot.schemaVersion >= kPatchSchemaVersion)
            return;
         if (snapshot.schemaVersion < 4)
            seedDefaultMidiCcBindings(snapshot);
         snapshot.schemaVersion = kPatchSchemaVersion;
      }
   } // namespace wasm
} // namespace bespoke
