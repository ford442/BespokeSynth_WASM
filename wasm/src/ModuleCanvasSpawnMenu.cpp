/**
 * BespokeSynth WASM - Canvas spawn menu (category chips, search, keyboard selection, scrolling)
 * and its "find module" mode (the same search over modules already on the canvas).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/ModuleHelp.h"
#include "BespokeWasm/PixelFont.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kMenuWidth = 280.0f;
         constexpr float kSearchHeight = 29.0f;
         constexpr float kCategoryHeight = 25.0f;
         constexpr float kRowHeight = 24.0f;
         constexpr int kMaxRows = 8;
         // Two lines of the selected module's help under the rows.
         constexpr float kDescriptionFont = 9.5f;
         constexpr float kDescriptionHeight = 34.0f;
         constexpr float kScrollbarWidth = 4.0f;

         constexpr int kKeyBackspace = 8;
         constexpr int kKeyEnter = 13;
         constexpr int kKeyEscape = 27;
         constexpr int kKeyPageUp = 33;
         constexpr int kKeyPageDown = 34;
         constexpr int kKeyUp = 38;
         constexpr int kKeyDown = 40;

         float spawnMenuHeight(int rows, bool chips)
         {
            return kSearchHeight + (chips ? kCategoryHeight : 0.0f) + 8.0f + static_cast<float>(rows) * kRowHeight +
                   10.0f + kDescriptionHeight;
         }

         std::string lowercase(std::string text)
         {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c)
                           {
                              return static_cast<char>(std::tolower(c));
                           });
            return text;
         }

         /** Characters of `query` in order (the spawn menu's fuzzy match). */
         bool fuzzyContains(const std::string& candidate, const std::string& query)
         {
            size_t q = 0;
            for (const char c : candidate)
            {
               if (q < query.size() && c == query[q])
                  ++q;
            }
            return q == query.size();
         }
      }

      std::vector<int> ModuleCanvas::findMenuModulesLocked() const
      {
         std::vector<int> ids;
         for (const int id : mZOrder)
         {
            const Module& module = *mModules.at(id);
            if (fuzzyContains(lowercase(module.displayName() + " " + module.getType()), mSpawnMenuSearch))
               ids.push_back(id);
         }
         std::stable_sort(ids.begin(), ids.end(), [this](int a, int b)
                          {
                             return lowercase(mModules.at(a)->displayName()) < lowercase(mModules.at(b)->displayName());
                          });
         return ids;
      }

      int ModuleCanvas::spawnMenuRowCountLocked() const
      {
         if (mMenuMode == MenuMode::Find)
            return static_cast<int>(findMenuModulesLocked().size());
         return static_cast<int>(spawnMenuTypes(mSpawnMenuCategory, mSpawnMenuSearch).size());
      }

      void ModuleCanvas::ensureSpawnSelectionVisibleLocked()
      {
         const int count = spawnMenuRowCountLocked();
         mSpawnMenuSelectedIndex = std::max(0, std::min(mSpawnMenuSelectedIndex, std::max(0, count - 1)));
         if (mSpawnMenuSelectedIndex < mSpawnMenuScroll)
            mSpawnMenuScroll = mSpawnMenuSelectedIndex;
         if (mSpawnMenuSelectedIndex >= mSpawnMenuScroll + kMaxRows)
            mSpawnMenuScroll = mSpawnMenuSelectedIndex - kMaxRows + 1;
         mSpawnMenuScroll = std::max(0, std::min(mSpawnMenuScroll, std::max(0, count - kMaxRows)));
      }

      bool ModuleCanvas::scrollSpawnMenuLocked(float deltaY, float mouseX, float mouseY)
      {
         if (!mSpawnMenuOpen || deltaY == 0.0f || !std::isfinite(deltaY))
            return false;
         const int count = spawnMenuRowCountLocked();
         const int rows = std::min(count, kMaxRows);
         const float menuHeight = spawnMenuHeight(std::max(rows, 1), mMenuMode == MenuMode::Spawn);
         if (mouseX < mSpawnMenuRenderX || mouseX > mSpawnMenuRenderX + kMenuWidth || mouseY < mSpawnMenuRenderY ||
             mouseY > mSpawnMenuRenderY + menuHeight)
            return false;
         // About one row per 50 px of wheel delta (a mouse notch is ~100), at least one.
         const int lines = std::max(1, std::min(kMaxRows, static_cast<int>(std::fabs(deltaY) / 50.0f)));
         const int maxScroll = std::max(0, count - kMaxRows);
         mSpawnMenuScroll = std::max(0, std::min(maxScroll, mSpawnMenuScroll + (deltaY > 0.0f ? lines : -lines)));
         // The selection rides along inside the window rather than pulling the window back.
         mSpawnMenuSelectedIndex =
         std::max(mSpawnMenuScroll, std::min(mSpawnMenuSelectedIndex, mSpawnMenuScroll + rows - 1));
         return true;
      }

      std::string ModuleCanvas::spawnMenuDescription() const
      {
         ReadLock lock(mMutex);
         if (!mSpawnMenuOpen || mMenuMode != MenuMode::Spawn)
            return {};
         const auto types = spawnMenuTypes(mSpawnMenuCategory, mSpawnMenuSearch);
         if (types.empty())
            return {};
         const int selected = std::min(mSpawnMenuSelectedIndex, static_cast<int>(types.size()) - 1);
         return ModuleHelp::instance().description(types[selected].type);
      }

      void ModuleCanvas::openSpawnMenu(float x, float y)
      {
         Lock lock(mMutex);
         closeContextMenu();
         mSpawnMenuOpen = true;
         mMenuMode = MenuMode::Spawn;
         mSpawnMenuX = x;
         mSpawnMenuY = y;
         mSpawnMenuSearch.clear();
         mSpawnMenuSelectedIndex = 0;
         mSpawnMenuScroll = 0;
      }

      void ModuleCanvas::openFindMenu()
      {
         Lock lock(mMutex);
         const float viewW = mViewWidth > 0 ? static_cast<float>(mViewWidth) : 1280.0f;
         openSpawnMenu(viewW * 0.5f - kMenuWidth * 0.5f, kTitleBarHeight + 4.0f);
         mMenuMode = MenuMode::Find;
      }

      bool ModuleCanvas::isFindMenuOpen() const
      {
         ReadLock lock(mMutex);
         return mSpawnMenuOpen && mMenuMode == MenuMode::Find;
      }

      void ModuleCanvas::closeSpawnMenu()
      {
         Lock lock(mMutex);
         mSpawnMenuOpen = false;
         mSpawnMenuCategory = -1;
         mMenuMode = MenuMode::Spawn;
      }

      void ModuleCanvas::renderSpawnMenu(Renderer2D& renderer, int viewWidth, int viewHeight)
      {
         // Keep the palette native so it shares the canvas transform and Bespoke visual language.
         // TypeScript only forwards browser-only input; a DOM overlay would be easier to iterate
         // on, but would need duplicate placement, focus, and renderer-backend coordination.
         if (!mSpawnMenuOpen)
            return;

         const bool find = mMenuMode == MenuMode::Find;
         const auto types = find ? std::vector<ModuleTypeInfo>{} : spawnMenuTypes(mSpawnMenuCategory, mSpawnMenuSearch);
         const auto modules = find ? findMenuModulesLocked() : std::vector<int>{};
         const int count = find ? static_cast<int>(modules.size()) : static_cast<int>(types.size());
         ensureSpawnSelectionVisibleLocked();
         const int rows = std::min(count, kMaxRows);
         const float menuHeight = spawnMenuHeight(std::max(rows, 1), !find);
         const float menuX = std::max(6.0f, std::min(mSpawnMenuX, static_cast<float>(viewWidth) - kMenuWidth - 6.0f));
         const float menuY = std::max(kTitleBarHeight + 4.0f,
                                      std::min(mSpawnMenuY, static_cast<float>(viewHeight) - menuHeight - 6.0f));
         mSpawnMenuRenderX = menuX;
         mSpawnMenuRenderY = menuY;

         renderer.fillColor(Color(0.12f, 0.12f, 0.14f, 0.98f));
         renderer.roundedRect(menuX, menuY, kMenuWidth, menuHeight, 5.0f);
         renderer.fill();
         renderer.strokeColor(Color(0.38f, 0.38f, 0.44f, 1.0f));
         renderer.strokeWidth(1.0f);
         renderer.roundedRect(menuX, menuY, kMenuWidth, menuHeight, 5.0f);
         renderer.stroke();

         const std::string placeholder = find ? "Find module on canvas..." : "Search modules...";
         const std::string searchLabel = mSpawnMenuSearch.empty() ? placeholder : mSpawnMenuSearch;
         drawText(renderer, menuX + 10.0f, textBaselineFromTop(renderer, menuY + 7.0f),
                  searchLabel.c_str(), mSpawnMenuSearch.empty() ? UITheme::kTextSecondary : UITheme::kTextPrimary, 12.0f);
         renderer.strokeColor(Color(0.28f, 0.28f, 0.33f, 1.0f));
         renderer.line(menuX + 8.0f, menuY + kSearchHeight, menuX + kMenuWidth - 8.0f, menuY + kSearchHeight);

         if (!find)
         {
            const std::vector<int> visibleChips = spawnMenuVisibleChips();
            for (size_t slot = 0; slot < visibleChips.size(); ++slot)
            {
               const SpawnMenuChip& chip = spawnMenuChip(visibleChips[slot]);
               const float chipX = menuX + 6.0f + static_cast<float>(slot) * kSpawnMenuChipPitch;
               if (mSpawnMenuCategory == chip.category)
               {
                  renderer.fillColor(Color(0.25f, 0.35f, 0.30f, 1.0f));
                  renderer.roundedRect(chipX, menuY + kSearchHeight + 3.0f, kSpawnMenuChipWidth, 18.0f, 3.0f);
                  renderer.fill();
               }
               drawText(renderer, chipX + 4.0f, textBaselineFromTop(renderer, menuY + kSearchHeight + 6.0f),
                        chip.label, UITheme::kTextSecondary, 9.0f);
            }
         }

         const float rowsY = menuY + kSearchHeight + (find ? 0.0f : kCategoryHeight) + 2.0f;
         if (count == 0)
         {
            drawText(renderer, menuX + 10.0f, textBaselineFromTop(renderer, rowsY + 5.0f),
                     find ? "No matching modules on the canvas" : "No matching modules", UITheme::kTextSecondary, 11.0f);
            return;
         }
         for (int row = 0; row < rows; ++row)
         {
            const int index = mSpawnMenuScroll + row;
            const float rowY = rowsY + static_cast<float>(row) * kRowHeight;
            if (index == mSpawnMenuSelectedIndex)
            {
               renderer.fillColor(Color(0.24f, 0.30f, 0.34f, 1.0f));
               renderer.rect(menuX + 5.0f, rowY, kMenuWidth - 10.0f - kScrollbarWidth, kRowHeight);
               renderer.fill();
            }
            if (find)
            {
               const Module& module = *mModules.at(modules[static_cast<size_t>(index)]);
               drawText(renderer, menuX + 11.0f, textBaselineFromTop(renderer, rowY + 4.0f),
                        module.displayName().c_str(), UITheme::kTextPrimary, 12.0f);
               renderer.fontSize(9.0f);
               const float typeW = renderer.textWidth(module.getType().c_str());
               drawText(renderer, menuX + kMenuWidth - 14.0f - typeW, textBaselineFromTop(renderer, rowY + 7.0f),
                        module.getType().c_str(), UITheme::kTextSecondary, 9.0f);
            }
            else
            {
               drawText(renderer, menuX + 11.0f, textBaselineFromTop(renderer, rowY + 4.0f),
                        types[static_cast<size_t>(index)].displayName.c_str(), UITheme::kTextPrimary, 12.0f);
            }
         }

         // Scrollbar when the list is longer than the window.
         if (count > kMaxRows)
         {
            const float trackH = static_cast<float>(rows) * kRowHeight;
            const float thumbH = std::max(12.0f, trackH * static_cast<float>(kMaxRows) / static_cast<float>(count));
            const float thumbY = rowsY + (trackH - thumbH) * static_cast<float>(mSpawnMenuScroll) /
                                         static_cast<float>(count - kMaxRows);
            renderer.fillColor(Color(0.22f, 0.22f, 0.26f, 1.0f));
            renderer.rect(menuX + kMenuWidth - 5.0f - kScrollbarWidth, rowsY, kScrollbarWidth, trackH);
            renderer.fill();
            renderer.fillColor(Color(0.45f, 0.45f, 0.52f, 1.0f));
            renderer.rect(menuX + kMenuWidth - 5.0f - kScrollbarWidth, thumbY, kScrollbarWidth, thumbH);
            renderer.fill();
         }

         const int selected = std::min(mSpawnMenuSelectedIndex, count - 1);
         const std::string description =
         find ? ModuleHelp::instance().description(mModules.at(modules[static_cast<size_t>(selected)])->serializedType())
              : ModuleHelp::instance().description(types[static_cast<size_t>(selected)].type);
         if (description.empty())
            return;
         const float descriptionY = rowsY + static_cast<float>(rows) * kRowHeight + 6.0f;
         renderer.strokeColor(Color(0.28f, 0.28f, 0.33f, 1.0f));
         renderer.line(menuX + 8.0f, descriptionY, menuX + kMenuWidth - 8.0f, descriptionY);
         renderer.fontSize(kDescriptionFont);
         const auto lines = wrapText(renderer, description, kMenuWidth - 20.0f, 2);
         for (size_t i = 0; i < lines.size(); ++i)
         {
            drawText(renderer, menuX + 10.0f,
                     textBaselineForLine(descriptionY + 5.0f, static_cast<int>(i), kDescriptionFont, 1.0f),
                     lines[i].c_str(), UITheme::kTextSecondary, kDescriptionFont);
         }
      }

      void ModuleCanvas::handleSpawnMenuHoverLocked(float x, float y)
      {
         const int count = spawnMenuRowCountLocked();
         const int rows = std::min(count, kMaxRows);
         const float rowsY = mSpawnMenuRenderY + kSearchHeight + (mMenuMode == MenuMode::Find ? 0.0f : kCategoryHeight) + 2.0f;
         if (x < mSpawnMenuRenderX || x > mSpawnMenuRenderX + kMenuWidth || y < rowsY)
            return;
         const int row = static_cast<int>((y - rowsY) / kRowHeight);
         if (row < rows)
            mSpawnMenuSelectedIndex = mSpawnMenuScroll + row;
      }

      void ModuleCanvas::handleSpawnMenuClickLocked(float x, float y)
      {
         const bool find = mMenuMode == MenuMode::Find;
         const int count = spawnMenuRowCountLocked();
         const int rows = std::min(count, kMaxRows);
         const float menuHeight = spawnMenuHeight(std::max(rows, 1), !find);
         const float menuX = mSpawnMenuRenderX;
         const float menuY = mSpawnMenuRenderY;

         if (x >= menuX && x <= menuX + kMenuWidth && y >= menuY && y <= menuY + menuHeight)
         {
            const float categoryY = menuY + kSearchHeight + 3.0f;
            if (!find && y >= categoryY && y <= categoryY + 18.0f)
            {
               const int chip = static_cast<int>(std::floor((x - menuX - 6.0f) / kSpawnMenuChipPitch));
               const std::vector<int> visibleChips = spawnMenuVisibleChips();
               if (chip >= 0 && chip < static_cast<int>(visibleChips.size()))
               {
                  mSpawnMenuCategory = spawnMenuChip(visibleChips[chip]).category;
                  mSpawnMenuSelectedIndex = 0;
                  mSpawnMenuScroll = 0;
               }
               return;
            }
            const float rowsY = menuY + kSearchHeight + (find ? 0.0f : kCategoryHeight) + 2.0f;
            const int row = static_cast<int>((y - rowsY) / kRowHeight);
            if (y >= rowsY && row < rows)
            {
               mSpawnMenuSelectedIndex = mSpawnMenuScroll + row;
               handleSpawnMenuKeyLocked(kKeyEnter, 0);
            }
            return;
         }
         closeSpawnMenu();
      }

      void ModuleCanvas::handleSpawnMenuKeyLocked(int keyCode, int modifiers)
      {
         const int count = spawnMenuRowCountLocked();
         if (keyCode == kKeyEscape)
         {
            closeSpawnMenu();
            return;
         }
         if (keyCode == kKeyBackspace)
         {
            if (!mSpawnMenuSearch.empty())
               mSpawnMenuSearch.pop_back();
            mSpawnMenuSelectedIndex = 0;
            mSpawnMenuScroll = 0;
            return;
         }
         if ((keyCode == kKeyUp || keyCode == kKeyDown) && count > 0)
         {
            const int step = keyCode == kKeyUp ? count - 1 : 1;
            mSpawnMenuSelectedIndex = (mSpawnMenuSelectedIndex + step) % count;
            ensureSpawnSelectionVisibleLocked();
            return;
         }
         if ((keyCode == kKeyPageUp || keyCode == kKeyPageDown) && count > 0)
         {
            const int step = keyCode == kKeyPageUp ? -kMaxRows : kMaxRows;
            mSpawnMenuSelectedIndex = std::max(0, std::min(count - 1, mSpawnMenuSelectedIndex + step));
            ensureSpawnSelectionVisibleLocked();
            return;
         }
         if (keyCode == kKeyEnter && count > 0)
         {
            const int selected = std::min(mSpawnMenuSelectedIndex, count - 1);
            if (mMenuMode == MenuMode::Find)
            {
               const int id = findMenuModulesLocked()[static_cast<size_t>(selected)];
               closeSpawnMenu();
               focusModule(id);
               return;
            }
            const auto types = spawnMenuTypes(mSpawnMenuCategory, mSpawnMenuSearch);
            const int id = createModule(types[static_cast<size_t>(selected)].type, canvasToWorldX(mSpawnMenuX),
                                        canvasToWorldY(mSpawnMenuY));
            closeSpawnMenu();
            if (id >= 0)
               selectOnlyLocked(id);
            return;
         }
         if ((modifiers & (2 | 4 | 8)) == 0 && keyCode >= 32 && keyCode <= 126)
            onTextInput(std::string(1, static_cast<char>(keyCode)));
      }

   } // namespace wasm
} // namespace bespoke
