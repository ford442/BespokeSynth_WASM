/**
 * BespokeSynth WASM - Comment / label node: a note on the canvas, edited from its context
 * menu ("Edit text"). Its text is the "text" string property, so it
 * saves with the patch and edits are undoable (SetString).
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/modules/WasmModules.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/Theme.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr float kCommentFont = 11.0f;
         constexpr float kCommentPad = 6.0f;
         constexpr float kCommentWidth = 180.0f;
         constexpr int kMaxCommentLines = 24;
      }

      CommentModule::CommentModule(int id)
      : Module(id, "comment", "Comment", ModuleCategory::Other)
      {
         setSize(kCommentWidth, kTitleBarHeight + 2.0f * kCommentPad + textLineSpacing(kCommentFont, 1.0f));
      }

      void CommentModule::setStringProperty(const std::string& name, const std::string& value)
      {
         if (name != "text")
            return;
         mText = value;
         // Grow with the text: one line per newline plus a rough wrap estimate (the exact wrap
         // needs a renderer, and render() clips to the box).
         int lines = 1;
         int column = 0;
         for (const char c : mText)
         {
            if (c == '\n' || ++column > 28)
            {
               ++lines;
               column = 0;
            }
         }
         lines = std::min(lines, kMaxCommentLines);
         setSize(kCommentWidth, kTitleBarHeight + 2.0f * kCommentPad +
                                static_cast<float>(lines) * textLineSpacing(kCommentFont, 1.0f));
      }

      std::string CommentModule::getStringProperty(const std::string& name) const
      {
         return name == "text" ? mText : std::string();
      }

      std::vector<std::string> CommentModule::stringPropertyNames() const
      {
         return { "text" };
      }

      void CommentModule::render(Renderer2D& renderer, float offsetX, float offsetY, float scale)
      {
         const float screenX = (mX + offsetX) * scale;
         const float screenY = (mY + offsetY) * scale;
         const float w = mWidth * scale;
         const float h = mHeight * scale;

         renderer.fillColor(Color(0.20f, 0.19f, 0.13f, 0.92f));
         renderer.roundedRect(screenX, screenY, w, h, 4.0f * scale);
         renderer.fill();
         renderTitleBar(renderer, screenX, screenY, scale);

         const float font = kCommentFont * scale;
         if (font < 3.0f)
            return; // unreadable: the box alone marks it
         renderer.fontSize(font);
         const std::string shown = mText.empty() ? std::string("Right-click > Edit text") : mText;
         const Color color = mText.empty() ? UITheme::kTextSecondary : Color(0.95f, 0.92f, 0.78f, 1.0f);
         const float contentTop = screenY + (kTitleBarHeight + kCommentPad) * scale;
         const int maxLines =
         std::max(1, static_cast<int>(std::floor((h - (kTitleBarHeight + kCommentPad) * scale) /
                                                 textLineSpacing(font, 1.0f))));
         const auto lines = wrapText(renderer, shown, w - 2.0f * kCommentPad * scale, maxLines);
         for (size_t i = 0; i < lines.size(); ++i)
         {
            drawText(renderer, screenX + kCommentPad * scale,
                     textBaselineForLine(contentTop, static_cast<int>(i), font, 1.0f), lines[i].c_str(), color,
                     font);
         }
      }

   } // namespace wasm
} // namespace bespoke
