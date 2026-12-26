/**
 * BespokeSynth WASM - Canvas UI and slot store of the snapshots module
 */

#include "BespokeWasm/modules/SnapshotsModule.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/WasmJson.h"
#include "BespokeWasm/WasmPatchState.h"
#include "BespokeWasm/adapters/SnapshotsModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr int kColumns = 4;
         constexpr int kRows = kMaxSceneSlots / kColumns;
         constexpr float kSlotStep = 22.0f;
         constexpr float kSlotHeight = 19.0f;
         constexpr float kSlotGap = 3.0f;
         constexpr float kButtonTop = static_cast<float>(kRows) * kSlotStep + 1.0f;
         constexpr float kButtonHeight = 16.0f;
         constexpr float kButtonWidth = 48.0f;
         constexpr float kHeader = kButtonTop + kButtonHeight + 6.0f;
         constexpr float kPanelWidth = 248.0f;

         float slotWidth(float headerWidth)
         {
            return headerWidth / static_cast<float>(kColumns);
         }
      }

      Color sceneColor(int index)
      {
         const Color colors[kSceneColors] = {
            UITheme::kAccentCyan,
            UITheme::kAccentGreen,
            UITheme::kAccentAmber,
            UITheme::kAccentMagenta,
            Color(0.95f, 0.38f, 0.35f, 1.0f),
            Color(0.55f, 0.60f, 1.00f, 1.0f),
            Color(0.80f, 0.90f, 0.35f, 1.0f),
            Color(0.75f, 0.75f, 0.80f, 1.0f),
         };
         return colors[std::clamp(index, 0, kSceneColors - 1)];
      }

      // --- Store ---

      size_t SceneSlot::valueCount() const
      {
         size_t count = 0;
         for (const auto& [id, controls] : values)
            count += controls.size();
         return count;
      }

      std::string SceneStore::toJson() const
      {
         std::string out = "{\"slots\":[";
         bool firstSlot = true;
         for (size_t s = 0; s < slots.size(); ++s)
         {
            const SceneSlot& slot = slots[s];
            if (!slot.filled && slot.name.empty() && slot.color == 0)
               continue;
            out += firstSlot ? "" : ",";
            firstSlot = false;
            out += "{\"slot\":" + std::to_string(s) + ",\"name\":\"" + json::escapeJson(slot.name) +
                   "\",\"color\":" + std::to_string(slot.color);
            if (slot.filled)
            {
               out += ",\"values\":{";
               bool firstModule = true;
               for (const auto& [id, controls] : slot.values)
               {
                  out += (firstModule ? "\"" : ",\"") + std::to_string(id) + "\":{";
                  firstModule = false;
                  bool firstControl = true;
                  for (const auto& [name, value] : controls)
                  {
                     // Nine digits bring a float back exactly, so a recall right after a capture changes nothing.
                     char number[32];
                     std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(value));
                     out += (firstControl ? "\"" : ",\"") + json::escapeJson(name) + "\":" + number;
                     firstControl = false;
                  }
                  out += "}";
               }
               out += "}";
            }
            out += "}";
         }
         out += "]";
         if (!scope.empty())
         {
            out += ",\"scope\":[";
            for (size_t i = 0; i < scope.size(); ++i)
               out += (i ? "," : "") + std::to_string(scope[i]);
            out += "]";
         }
         return out + "}";
      }

      SceneStore SceneStore::fromJson(const std::string& text)
      {
         SceneStore store;
         json::JsonValue root;
         std::string error;
         json::JsonParser parser(text);
         if (text.empty() || !parser.parse(root, error) || root.type != json::JsonValue::Type::Object)
            return store;
         const json::JsonValue* slots = root.get("slots");
         if (slots && slots->type == json::JsonValue::Type::Array)
         {
            for (const json::JsonValue& entry : slots->arrayValue)
            {
               const int index = entry.type == json::JsonValue::Type::Object ? json::intOr(entry.get("slot"), -1) : -1;
               if (index < 0 || index >= kMaxSceneSlots)
                  continue;
               SceneSlot slot;
               slot.name = json::stringOr(entry.get("name"), "");
               truncateUtf8(slot.name, kMaxSceneNameLength);
               slot.color = std::clamp(json::intOr(entry.get("color"), 0), 0, kSceneColors - 1);
               const json::JsonValue* values = entry.get("values");
               slot.filled = values && values->type == json::JsonValue::Type::Object;
               int count = 0;
               for (const auto& [module, controls] : slot.filled ? values->objectValue
                                                                 : std::map<std::string, json::JsonValue>{})
               {
                  const int id = std::atoi(module.c_str());
                  if (controls.type != json::JsonValue::Type::Object || id < 0 || std::to_string(id) != module)
                     continue;
                  for (const auto& [name, value] : controls.objectValue)
                  {
                     if (value.type == json::JsonValue::Type::Number && std::isfinite(value.numberValue) &&
                         ++count <= kMaxSceneTargets)
                        slot.values[id][name] = json::saturateToFloat(value.numberValue);
                  }
               }
               store.slots[static_cast<size_t>(index)] = std::move(slot);
            }
         }
         const json::JsonValue* scope = root.get("scope");
         if (scope && scope->type == json::JsonValue::Type::Array)
         {
            for (const json::JsonValue& id : scope->arrayValue)
            {
               const int module = json::intOr(&id, -1);
               if (module >= 0 && std::find(store.scope.begin(), store.scope.end(), module) == store.scope.end())
                  store.scope.push_back(module);
            }
         }
         return store;
      }

      void SceneStore::remapModules(const std::unordered_map<int, int>& ids, bool keepOthers)
      {
         auto target = [&](int id)
         {
            const auto it = ids.find(id);
            return it != ids.end() ? it->second : (keepOthers ? id : -1);
         };
         for (SceneSlot& slot : slots)
         {
            std::map<int, std::map<std::string, float>> values;
            for (auto& [id, controls] : slot.values)
            {
               if (const int to = target(id); to >= 0)
                  values[to] = std::move(controls);
            }
            slot.values = std::move(values);
         }
         std::vector<int> modules;
         for (const int id : scope)
         {
            if (const int to = target(id); to >= 0)
               modules.push_back(to);
         }
         scope = std::move(modules);
      }

      // --- Panel ---

      SnapshotsModule::SnapshotsModule(int id, const WasmModuleAdapter& adapter)
      : GridPanelModule(id, adapter, kPanelWidth, kHeader)
      {
      }

      void SnapshotsModule::setStringProperty(const std::string& name, const std::string& value)
      {
         if (name == "scenes")
            mStore = SceneStore::fromJson(value);
      }

      std::string SnapshotsModule::getStringProperty(const std::string& name) const
      {
         return name == "scenes" ? mStore.toJson() : std::string();
      }

      bool SnapshotsModule::absorbTap(const ModuleTap& tap)
      {
         SceneTapData data;
         std::memcpy(&data, tap.data, sizeof(data));
         mLive.active = std::min<int>(data.active, kMaxSceneSlots);
         mLive.pending = std::min<int>(data.pending, kMaxSceneSlots);
         mLive.progress = std::isfinite(data.progress) ? std::clamp(data.progress, 0.0f, 1.0f) : 1.0f;
         return false;
      }

      int SnapshotsModule::slotAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop();
         if (x < 0.0f || y < 0.0f || x >= headerWidth() || y >= static_cast<float>(kRows) * kSlotStep)
            return -1;
         const int column = std::min(kColumns - 1, static_cast<int>(x / slotWidth(headerWidth())));
         return static_cast<int>(y / kSlotStep) * kColumns + column;
      }

      bool SnapshotsModule::storeButtonAt(float worldX, float worldY) const
      {
         const float x = worldX - mX - kSidePad;
         const float y = worldY - mY - headerTop() - kButtonTop;
         return x >= 0.0f && x < kButtonWidth && y >= 0.0f && y < kButtonHeight;
      }

      std::string SnapshotsModule::controlNameAt(float worldX, float worldY) const
      {
         const float y = worldY - mY - headerTop();
         if (y >= 0.0f && y < mHeaderHeight)
            return {}; // the slots are not controls
         return GridPanelModule::controlNameAt(worldX, worldY);
      }

      void SnapshotsModule::renderHeader(Renderer2D& renderer, float originX, float originY, float scale)
      {
         const float font = UITheme::kValueFontSize * scale;
         const float step = slotWidth(headerWidth()) * scale;
         const float width = step - kSlotGap * scale;
         const float height = kSlotHeight * scale;
         const int active = activeSlot();
         renderer.fontSize(font);
         for (int s = 0; s < kMaxSceneSlots; ++s)
         {
            const SceneSlot& slot = mStore.slots[static_cast<size_t>(s)];
            const float x = originX + static_cast<float>(s % kColumns) * step;
            const float y = originY + static_cast<float>(s / kColumns) * kSlotStep * scale;
            Color color = sceneColor(slot.color);
            color.a = slot.filled ? (s == active ? 0.85f : 0.28f) : 0.07f;
            renderer.fillColor(color);
            renderer.roundedRect(x, y, width, height, 3.0f * scale);
            renderer.fill();
            if (s == active && mLive.progress < 1.0f)
            {
               // How far the morph is.
               renderer.fillColor(UITheme::kTextPrimary);
               renderer.rect(x, y + height - 2.0f * scale, width * mLive.progress, 2.0f * scale);
               renderer.fill();
            }
            if (s == pendingSlot() || (mStoring && !slot.filled))
            {
               renderer.strokeColor(s == pendingSlot() ? UITheme::kTextPrimary : sceneColor(slot.color));
               renderer.strokeWidth(std::max(1.0f, 1.5f * scale));
               renderer.roundedRect(x, y, width, height, 3.0f * scale);
               renderer.stroke();
            }
            const std::string label = slot.name.empty() ? std::to_string(s + 1) : std::to_string(s + 1) + " " + slot.name;
            char text[64];
            truncateWithEllipsis(renderer, label.c_str(), width - 8.0f * scale, text, sizeof(text));
            drawText(renderer, x + 4.0f * scale, textBaselineCentered(y + height * 0.5f, font), text,
                     s == active && slot.filled ? Color(0.05f, 0.05f, 0.07f, 1.0f)
                                                : (slot.filled ? UITheme::kTextPrimary : UITheme::kTextSecondary),
                     font);
         }

         const float buttonY = originY + kButtonTop * scale;
         const float middle = buttonY + kButtonHeight * 0.5f * scale;
         renderer.fillColor(mStoring ? UITheme::kAccentAmber : Color(0.2f, 0.2f, 0.23f, 1.0f));
         renderer.roundedRect(originX, buttonY, kButtonWidth * scale, kButtonHeight * scale, 3.0f * scale);
         renderer.fill();
         drawText(renderer, originX + 6.0f * scale, textBaselineCentered(middle, font), "Store",
                  mStoring ? Color(0.05f, 0.05f, 0.07f, 1.0f) : UITheme::kTextPrimary, font);

         char status[96];
         if (mStoring)
            std::snprintf(status, sizeof(status), "Click a slot to capture");
         else
         {
            const size_t held = active >= 0 ? mStore.slots[static_cast<size_t>(active)].valueCount() : 0;
            int length = 0;
            if (!mStore.scope.empty())
               length = std::snprintf(status, sizeof(status), "%zu modules", mStore.scope.size());
            else if (held > 0)
               length = std::snprintf(status, sizeof(status), "%zu controls", held);
            else
               length = std::snprintf(status, sizeof(status), "All modules");
            if (mLeftOut > 0)
               std::snprintf(status + length, sizeof(status) - static_cast<size_t>(length), ", %d left out", mLeftOut);
         }
         drawText(renderer, originX + (kButtonWidth + 8.0f) * scale, textBaselineCentered(middle, font), status,
                  UITheme::kTextSecondary, font);
      }

   } // namespace wasm
} // namespace bespoke
