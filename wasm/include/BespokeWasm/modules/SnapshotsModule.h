/**
 * BespokeSynth WASM - Canvas UI and slot store of the snapshots module
 *
 * The slots are kept by module id and control name, so a recall skips what is gone. They are saved
 * as one JSON string property ("scenes"), which also makes every slot edit an ordinary SetString
 * undo step. What a slot holds, recalling and publishing are the canvas's (ModuleCanvasScenes.cpp);
 * this class stores, draws and hit-tests.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include "BespokeWasm/WasmParams.h"
#include "BespokeWasm/modules/SequencerPanels.h"

#include <array>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      constexpr int kSceneColors = 8;
      constexpr size_t kMaxSceneNameLength = 32;

      struct SceneSlot
      {
         bool filled = false;
         std::string name;
         int color = 0; // sceneColor()
         /** Control values by module id, then control name. */
         std::map<int, std::map<std::string, float>> values;

         size_t valueCount() const;
      };

      struct SceneStore
      {
         std::array<SceneSlot, kMaxSceneSlots> slots;
         /** Modules a capture reads; empty: all of them. */
         std::vector<int> scope;

         std::string toJson() const;
         /** Reads what toJson() wrote; anything else in the text is skipped. */
         static SceneStore fromJson(const std::string& text);
         /** Follows modules to new ids (patch load, paste). A module `ids` lacks is dropped unless `keepOthers`. */
         void remapModules(const std::unordered_map<int, int>& ids, bool keepOthers);
      };

      Color sceneColor(int index);

      class SnapshotsModule : public GridPanelModule
      {
      public:
         SnapshotsModule(int id, const WasmModuleAdapter& adapter);

         void setStringProperty(const std::string& name, const std::string& value) override;
         std::string getStringProperty(const std::string& name) const override;
         std::vector<std::string> stringPropertyNames() const override { return { "scenes" }; }

         bool absorbTap(const ModuleTap& tap) override;
         bool wantsLiveFrames(bool transportPlaying) const override { return transportPlaying; }
         std::string controlNameAt(float worldX, float worldY) const override;

         const SceneStore& store() const { return mStore; }
         void remapModules(const std::unordered_map<int, int>& ids, bool keepOthers) { mStore.remapModules(ids, keepOthers); }

         /** Slot cell under a world point, or -1. */
         int slotAt(float worldX, float worldY) const;
         /** The Store button: the next slot clicked is captured, not recalled. */
         bool storeButtonAt(float worldX, float worldY) const;
         bool isStoring() const { return mStoring; }
         void setStoring(bool storing) { mStoring = storing; }

         /** Slot playing (while the transport runs) or last recalled here; -1 for none. */
         int activeSlot() const { return mLive.active > 0 ? mLive.active - 1 : mRecalled; }
         int pendingSlot() const { return static_cast<int>(mLive.pending) - 1; }
         float morphProgress() const { return mLive.active > 0 ? mLive.progress : 1.0f; }
         void setRecalledSlot(int slot) { mRecalled = slot; }
         /** Controls in reach that no slot can hold (kParamRepublish), for the status line. */
         void setLeftOutCount(int count) { mLeftOut = count; }

      protected:
         void renderHeader(Renderer2D& renderer, float originX, float originY, float scale) override;

      private:
         struct LiveState
         {
            int active = 0; // as SceneTapData: from 1, 0 for none
            int pending = 0;
            float progress = 1.0f;
         };

         SceneStore mStore;
         LiveState mLive;
         int mRecalled = -1;
         int mLeftOut = 0;
         bool mStoring = false;
      };

   } // namespace wasm
} // namespace bespoke
