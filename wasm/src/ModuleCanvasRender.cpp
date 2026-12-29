/**
 * BespokeSynth WASM
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/ModuleFactory.h"
#include "BespokeWasm/WasmModuleAdapter.h"
#include "BespokeWasm/AudioAnalysis.h"
#include "BespokeWasm/Theme.h"
#include "BespokeWasm/PixelFont.h"
#include "BespokeWasm/WidgetPainter.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>

namespace bespoke
{
   namespace wasm
   {
      Color ModuleCanvas::getCategoryColor(ModuleCategory cat)
      {
         return categoryColor(cat);
      }

      void ModuleCanvas::renderTitleBar(Renderer2D& renderer, int viewWidth)
      {
         float w = static_cast<float>(viewWidth);

         // Title bar background
         renderer.fillColor(UITheme::kToolbarBg);
         renderer.rect(0, 0, w, kTitleBarHeight);
         renderer.fill();

         // Title bar bottom border: the row just under the bar. A 1px line centred on a whole
         // pixel has both neighbouring pixel centres on its edges, and GL (origin bottom-left)
         // and WebGPU (origin top-left) break that tie on opposite rows; centring it on the
         // pixel row draws the same row on both backends.
         renderer.strokeColor(UITheme::kToolbarBorder);
         renderer.strokeWidth(1.0f);
         renderer.line(0, kTitleBarHeight + 0.5f, w, kTitleBarHeight + 0.5f);

         float btnX = spawnButtonX();
         float btnW = 112.0f;
         float btnH = 24.0f;
         float btnY = 8.0f;
         renderer.fillColor(mSpawnMenuOpen ? Color(0.25f, 0.25f, 0.30f, 1.0f)
                                           : Color(0.18f, 0.18f, 0.20f, 1.0f));
         renderer.roundedRect(btnX, btnY, btnW, btnH, 3.0f);
         renderer.fill();
         renderer.strokeColor(Color(0.30f, 0.70f, 0.50f, 1.0f));
         renderer.strokeWidth(1.0f);
         renderer.roundedRect(btnX, btnY, btnW, btnH, 3.0f);
         renderer.stroke();
         drawText(renderer, btnX + 8.0f, textBaselineCentered(btnY + btnH * 0.5f, 11.0f),
                  "Add module  /", UITheme::kTextSecondary, 11.0f);

         renderer.fillColor(mShowAnalyzer ? Color(0.25f, 0.25f, 0.30f, 1.0f)
                                          : Color(0.18f, 0.18f, 0.20f, 1.0f));
         renderer.roundedRect(analyzerButtonX(), btnY, kAnalyzerButtonWidth, btnH, 3.0f);
         renderer.fill();
         drawText(renderer, analyzerButtonX() + 8.0f, textBaselineCentered(btnY + btnH * 0.5f, 11.0f),
                  "Analyzer", UITheme::kTextPrimary, 11.0f);

         // Zoom to fit (Shift+1); hidden on narrow views where it would overlap.
         if (fitButtonX() + kFitButtonWidth <= w - 8.0f)
         {
            renderer.fillColor(Color(0.18f, 0.18f, 0.20f, 1.0f));
            renderer.roundedRect(fitButtonX(), btnY, kFitButtonWidth, btnH, 3.0f);
            renderer.fill();
            drawText(renderer, fitButtonX() + 12.0f, textBaselineCentered(btnY + btnH * 0.5f, 11.0f), "Fit",
                     UITheme::kTextPrimary, 11.0f);
         }
      }

      void ModuleCanvas::renderMidiOverlay(Renderer2D& renderer, int viewWidth, float canvasTop) const
      {
         // CC badges under each mapped module, e.g. "CC74 cutoff".
         const float badgeFont = 8.0f * mScale;
         std::map<int, int> badgeRows;
         for (const auto& binding : mMidiCcMap)
         {
            const Module* module = getModule(binding.moduleId);
            if (!module)
               continue;
            const int row = badgeRows[binding.moduleId]++;
            char badge[48];
            snprintf(badge, sizeof(badge), "CC%d %.20s", binding.cc, binding.controlName.c_str());
            const float x = (module->getX() + mOffsetX) * mScale;
            const float y = (module->getY() + module->getHeight() + mOffsetY) * mScale + canvasTop +
                            (2.0f + static_cast<float>(row) * 10.0f) * mScale;
            drawText(renderer, x + 2.0f * mScale, textBaselineFromTop(y, badgeFont), badge,
                     Color(0.45f, 0.80f, 0.95f, 0.8f), badgeFont);
         }

         if (mMidiLearnModuleId < 0)
            return;
         const Module* target = getModule(mMidiLearnModuleId);
         if (!target)
            return;
         const float x = (target->getX() + mOffsetX) * mScale;
         const float y = (target->getY() + mOffsetY) * mScale + canvasTop;
         renderer.strokeColor(Color(1.0f, 0.62f, 0.15f, 1.0f));
         renderer.strokeWidth(2.0f);
         renderer.roundedRect(x - 3.0f, y - 3.0f, target->getWidth() * mScale + 6.0f,
                              target->getHeight() * mScale + 6.0f, 5.0f);
         renderer.stroke();

         char banner[128];
         snprintf(banner, sizeof(banner), "MIDI learn: %s > %s - move a controller (Esc cancels, Del clears)",
                  target->getName().c_str(), mMidiLearnControl.c_str());
         renderer.fontSize(11.0f);
         const float bannerW = renderer.textWidth(banner) + 16.0f;
         const float bannerX = std::max(6.0f, (static_cast<float>(viewWidth) - bannerW) * 0.5f);
         const float bannerY = canvasTop + 6.0f;
         renderer.fillColor(Color(0.25f, 0.16f, 0.05f, 0.92f));
         renderer.roundedRect(bannerX, bannerY, bannerW, 20.0f, 4.0f);
         renderer.fill();
         drawText(renderer, bannerX + 8.0f, textBaselineFromTop(renderer, bannerY + 4.0f), banner,
                  Color(1.0f, 0.78f, 0.45f, 1.0f), 11.0f);
      }

      void ModuleCanvas::renderHoverHelp(Renderer2D& renderer, int viewWidth, int viewHeight)
      {
         // About a third of a second of dwell before the tooltip shows, as on the desktop.
         constexpr int kDwellFrames = kHoverDwellFrames;
         constexpr float kFont = 10.0f;
         constexpr float kMaxWidth = 240.0f;
         constexpr float kPad = 6.0f;
         if (mHoverModuleId < 0 || ++mHoverFrames < kDwellFrames)
            return;
         const std::string text = hoverHelpText();
         if (text.empty())
            return;
         renderer.fontSize(kFont);
         const auto lines = wrapText(renderer, text, kMaxWidth, 6);
         float width = 0.0f;
         for (const auto& line : lines)
            width = std::max(width, renderer.textWidth(line.c_str()));
         const float lineStep = textLineSpacing(kFont, 1.0f);
         const float boxW = width + kPad * 2.0f;
         const float boxH = lineStep * static_cast<float>(lines.size()) + kPad * 2.0f - 4.0f;
         // Below-right of the pointer, flipped inside the view at the edges.
         float boxX = mLastMouseX + 14.0f;
         float boxY = mLastMouseY + 18.0f;
         if (boxX + boxW > static_cast<float>(viewWidth) - 4.0f)
            boxX = std::max(4.0f, mLastMouseX - boxW - 6.0f);
         if (boxY + boxH > static_cast<float>(viewHeight) - 4.0f)
            boxY = std::max(kTitleBarHeight, mLastMouseY - boxH - 6.0f);

         renderer.fillColor(Color(0.10f, 0.10f, 0.12f, 0.96f));
         renderer.roundedRect(boxX, boxY, boxW, boxH, 3.0f);
         renderer.fill();
         renderer.strokeColor(Color(0.42f, 0.42f, 0.48f, 1.0f));
         renderer.strokeWidth(1.0f);
         renderer.roundedRect(boxX, boxY, boxW, boxH, 3.0f);
         renderer.stroke();
         for (size_t i = 0; i < lines.size(); ++i)
         {
            drawText(renderer, boxX + kPad, textBaselineForLine(boxY + kPad, static_cast<int>(i), kFont, 1.0f),
                     lines[i].c_str(), UITheme::kTextPrimary, kFont);
         }
      }

      ModuleCanvas::RenderStats ModuleCanvas::lastRenderStats() const
      {
         ReadLock lock(mMutex);
         return mRenderStats;
      }

      void ModuleCanvas::renderSelectionOverlay(Renderer2D& renderer)
      {
         const auto selection = [](float alpha)
         {
            const Color& color = UITheme::kSelection;
            return Color(color.r, color.g, color.b, color.a * alpha);
         };
         renderer.strokeColor(selection(0.95f));
         renderer.strokeWidth(1.5f);
         for (const int id : mSelection)
         {
            const auto it = mModules.find(id);
            if (it == mModules.end())
               continue;
            const Module& module = *it->second;
            const float x = worldToScreenX(module.getX());
            const float y = worldToScreenY(module.getY());
            renderer.roundedRect(x - 2.0f, y - 2.0f, module.getWidth() * mScale + 4.0f,
                                 module.visualHeight() * mScale + 4.0f, 4.0f);
            renderer.stroke();
         }

         if (!mIsMarquee)
            return;
         const float x = std::min(mMarqueeStartX, mMarqueeEndX);
         const float y = std::min(mMarqueeStartY, mMarqueeEndY);
         const float w = std::fabs(mMarqueeEndX - mMarqueeStartX);
         const float h = std::fabs(mMarqueeEndY - mMarqueeStartY);
         renderer.fillColor(selection(0.10f));
         renderer.rect(x, y, w, h);
         renderer.fill();
         renderer.strokeColor(selection(0.7f));
         renderer.strokeWidth(1.0f);
         renderer.rect(x, y, w, h);
         renderer.stroke();
      }

      bool ModuleCanvas::moduleOnScreenLocked(const Module& module) const
      {
         constexpr float kCullMargin = 12.0f; // as in render(): strokes, glow and port circles
         const float x = worldToScreenX(module.getX());
         const float y = worldToScreenY(module.getY());
         return x + module.getWidth() * mScale >= -kCullMargin && x <= static_cast<float>(mViewWidth) + kCullMargin &&
                y + module.visualHeight() * mScale >= kTitleBarHeight - kCullMargin &&
                y <= static_cast<float>(mViewHeight) + kCullMargin;
      }

      bool ModuleCanvas::needsRedraw() const
      {
         ReadLock lock(mMutex);
         if (mMutex.revision.load(std::memory_order_relaxed) != mDrawnRevision)
            return true;
         // Both are counted in drawn frames, so they need them to arrive: text that sharpens once a pan
         // or zoom has ended, and the tooltip that appears after a dwell.
         if (mViewMoveFrames > 0)
            return true;
         return mHoverModuleId >= 0 && mHoverFrames < kHoverDwellFrames;
      }

      bool ModuleCanvas::hasLiveContent() const
      {
         ReadLock lock(mMutex);
         const bool playing = mTransport && mTransport->isPlaying();
         // The docked analyzer needs the same room render() asks for.
         if (mShowAnalyzer && playing && mViewWidth >= 40 && mViewHeight >= 175)
            return true;
         for (const auto& [id, module] : mModules)
         {
            if (module->wantsLiveFrames(playing) && moduleOnScreenLocked(*module))
               return true;
         }
         // Cables on screen that show their signal (none while stopped or with activity Off).
         if (!mSignalWatches.empty())
            return true;
         // The playhead of the note editor, though the module itself may be out of sight.
         return playing && mRoll->isOpen();
      }

      void ModuleCanvas::render(Renderer2D& renderer, int viewWidth, int viewHeight)
      {
         ReadLock lock(mMutex);
         // Taken first: a mutation after this point (another thread, a callback) asks for the next frame.
         mDrawnRevision = mMutex.revision.load(std::memory_order_relaxed);
         mViewWidth = viewWidth;
         mViewHeight = viewHeight;
         mRenderStats = {};
         float canvasTop = kTitleBarHeight;
         float canvasHeight = static_cast<float>(viewHeight) - canvasTop;
         const float viewW = static_cast<float>(viewWidth);
         const float viewH = static_cast<float>(viewHeight);

         // Canvas background with grid
         renderer.fillColor(UITheme::kCanvasBg);
         renderer.rect(0, canvasTop, viewW, canvasHeight);
         renderer.fill();

         // Grid dots: one shader quad on the batched backends, however far out the view is zoomed.
         renderer.fillColor(UITheme::kCanvasGrid);
         renderer.drawDotGrid(0.0f, canvasTop, viewW, canvasHeight, 50.0f * mScale, mOffsetX * mScale,
                              mOffsetY * mScale + canvasTop, 1.0f);

         // Cull against the canvas area with a margin for strokes, glow and port circles.
         constexpr float kCullMargin = 12.0f;
         const auto visible = [&](float minX, float minY, float maxX, float maxY)
         {
            return maxX >= -kCullMargin && minX <= viewW + kCullMargin && maxY >= canvasTop - kCullMargin &&
                   minY <= viewH + kCullMargin;
         };

         // Cables: collected first, so the whole scene's glows and cores are one batch each.
         std::vector<Cable>& cables = mCableScratch;
         cables.clear();
         const bool live = liveCablesLocked();
         mWatchScratch.clear();
         mWatchStateScratch.clear();
         mCableDots.clear();
         if (live)
         {
            // Sized before any cable points into them.
            cables.reserve(mConnections.size() + 1);
            if (mCableActivity == CableActivity::Full)
               mWaveScratch.resize((mConnections.size() + 1) * static_cast<size_t>(kMaxWavePoints));
         }
         for (const auto& conn : mConnections)
         {
            float srcX = 0.0f, srcY = 0.0f, dstX = 0.0f, dstY = 0.0f;
            if (!cableScreenEnds(conn, srcX, srcY, dstX, dstY))
               continue;
            const CableCurve curve(srcX, srcY, dstX, dstY, kCableSag);
            float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
            curve.bounds(minX, minY, maxX, maxY);
            if (!visible(minX, minY, maxX, maxY))
            {
               ++mRenderStats.cablesCulled;
               continue;
            }
            ++mRenderStats.cablesDrawn;
            cables.push_back({ curve, conn.color, 2.5f * mScale, conn.feedback });
            if (live)
               styleLiveCableLocked(conn, cables.back());
         }
         const size_t connected = cables.size();
         // What the engine should watch from now on: the outputs just drawn.
         const bool sameWatches = mWatchScratch.size() == mSignalWatches.size() &&
                                  std::equal(mWatchScratch.begin(), mWatchScratch.end(), mSignalWatches.begin(),
                                             [](const SignalWatch& a, const SignalWatch& b)
                                             {
                                                return a.moduleId == b.moduleId && a.port == b.port;
                                             });
         if (!sameWatches)
         {
            mSignalWatches = mWatchScratch;
            ++mSignalWatchGeneration;
         }
         mWatchStates = mWatchStateScratch;

         // The connection being dragged
         if (mIsConnecting)
         {
            const auto srcIt = mModules.find(mConnectSourceId);
            if (srcIt != mModules.end())
            {
               const Module& srcMod = *srcIt->second;
               const float srcX = worldToScreenX(srcMod.portWorldX(true));
               const float srcY = worldToScreenY(srcMod.portWorldY(mConnectSourcePort));
               const Color previewColor = mConnectTargetCompatible
                                          ? Color(0.7f, 0.7f, 0.75f, 0.75f)
                                          : Color(0.95f, 0.2f, 0.2f, 0.85f);
               cables.push_back({ CableCurve(srcX, srcY, mConnectEndX, mConnectEndY, 0.15f), previewColor, 2.0f, false });
            }
         }
         WidgetPainter(renderer).drawCables(cables.data(), cables.size());

         // A feedback cable is dashed, with an amber bead at its middle (one quantum of delay).
         for (size_t i = 0; i < connected; ++i)
         {
            if (!cables[i].dashed)
               continue;
            float midX = 0.0f, midY = 0.0f;
            cables[i].curve.point(0.5f, midX, midY);
            renderer.fillColor(UITheme::kAccentAmber);
            renderer.circle(midX, midY, 4.0f * mScale);
            renderer.fill();
         }
         renderCableDots(renderer);

         // Text on the modules moves with them while the user pans or zooms, and sits on whole device
         // pixels once they have stopped.
         renderer.snapText(mViewMoveFrames == 0);
         if (mViewMoveFrames > 0)
            --mViewMoveFrames;

         // Draw modules bottom to top, so the last one raised is drawn (and hit-tested) first.
         for (const int id : mZOrder)
         {
            const auto it = mModules.find(id);
            if (it == mModules.end())
               continue;
            Module& module = *it->second;
            const float x = worldToScreenX(module.getX());
            const float y = worldToScreenY(module.getY());
            if (!visible(x, y, x + module.getWidth() * mScale, y + module.visualHeight() * mScale))
            {
               ++mRenderStats.modulesCulled;
               continue;
            }
            ++mRenderStats.modulesDrawn;
            if (module.isMinimized())
               module.renderMinimized(renderer, mOffsetX, mOffsetY + canvasTop / mScale, mScale);
            else
               module.render(renderer, mOffsetX, mOffsetY + canvasTop / mScale, mScale);
            renderModulationOverlay(renderer, module);
            if (!module.isEnabled())
            {
               // Bypassed: dim the body and say so in the corner.
               renderer.fillColor(Color(0.0f, 0.0f, 0.0f, 0.35f));
               renderer.rect(x, y, module.getWidth() * mScale, module.visualHeight() * mScale);
               renderer.fill();
               if (mScale >= 0.5f)
               {
                  drawText(renderer, x + 4.0f, textBaselineFromTop(y + module.visualHeight() * mScale - 12.0f, 8.0f),
                           "BYPASSED", Color(1.0f, 0.7f, 0.3f, 0.9f), 8.0f);
               }
            }
            if (module.isStemArmed())
            {
               // Armed for stem recording: a record dot at the right of the title bar, lit while a take records.
               const float radius = std::max(2.5f, 4.0f * mScale);
               const float dotX = x + module.getWidth() * mScale - radius - 4.0f * mScale;
               const float dotY = y + Module::kTitleBarHeight * 0.5f * mScale;
               renderer.fillColor(mRecordingActive ? Color(1.0f, 0.22f, 0.2f, 1.0f) : Color(0.78f, 0.22f, 0.22f, 0.6f));
               renderer.circle(dotX, dotY, radius);
               renderer.fill();
            }
         }

         renderSelectionOverlay(renderer);
         renderTextEdit(renderer);
         renderMidiOverlay(renderer, viewWidth, canvasTop);
         renderer.snapText(true);

         // Docked live analyzer, fed by the audio callback's lock-free ring. WebGPU runs the
         // FFT in a compute pass (analyzer_fft.wgsl); other backends use the CPU path here.
         const bool editing = syncRollLocked(true);
         const float dock = dockTopLocked();
         if (mShowAnalyzer && viewWidth >= 40 && dock >= 175.0f)
         {
            const float panelWidth = std::min(200.0f, static_cast<float>(viewWidth) - 20.0f);
            const float analyzerX = static_cast<float>(viewWidth) - panelWidth - 10.0f;
            const float analyzerY = dock - 135.0f;
            renderer.fillColor(UITheme::kBgPanel);
            WidgetPainter(renderer).drawPanel(analyzerX, analyzerY, panelWidth, 105.0f, true);
            drawText(renderer, analyzerX + 8.0f, textBaselineFromTop(renderer, analyzerY + 5.0f),
                     "ANALYZER", UITheme::kTextSecondary, 9.0f);

            const float scopeX = analyzerX + 8.0f;
            const float scopeY = analyzerY + 20.0f;
            const float spectrumY = analyzerY + 61.0f;
            const float analyzerW = panelWidth - 16.0f;
            if (!renderer.drawLiveWaveform(scopeX, scopeY, analyzerW, 34.0f, UITheme::kAccentCyan))
            {
               std::array<float, 256> waveform{};
               AudioAnalysis::copyLatest(waveform.data(), static_cast<int>(waveform.size()));
               renderer.strokeColor(UITheme::kAccentCyan);
               WidgetPainter(renderer).drawWaveform(scopeX, scopeY, analyzerW, 34.0f, waveform.data(),
                                                    static_cast<int>(waveform.size()), false);
            }
            if (!renderer.drawLiveSpectrum(scopeX, spectrumY, analyzerW, 35.0f))
            {
               std::array<float, AudioAnalysis::kSpectrumBins> spectrum{};
               AudioAnalysis::computeSpectrum(spectrum.data(), static_cast<int>(spectrum.size()));
               WidgetPainter(renderer).drawSpectrum(scopeX, spectrumY, analyzerW, 35.0f, spectrum.data(),
                                                    static_cast<int>(spectrum.size()));
            }
         }

         // Render title bar on top
         renderTitleBar(renderer, viewWidth);
         if (editing)
            mRoll->render(renderer);
         renderSpawnMenu(renderer, viewWidth, viewHeight);
         renderContextMenu(renderer, viewWidth, viewHeight);
         renderHoverHelp(renderer, viewWidth, viewHeight);
         renderCableScope(renderer, viewWidth, viewHeight);

         if (editing && mRoll->layout().full)
            return;

         // Draw zoom indicator (right-aligned)
         renderer.fontSize(10.0f);
         char zoomText[32];
         snprintf(zoomText, sizeof(zoomText), "%.0f%%", mScale * 100.0f);
         const float zoomW = renderer.textWidth(zoomText);
         drawText(renderer, static_cast<float>(viewWidth) - zoomW - 10.0f,
                  textBaselineFromTop(renderer, dock - 18.0f),
                  zoomText, Color(0.55f, 0.55f, 0.60f, 0.85f), 10.0f);

         // Status line
         const bool playing = mTransport && mTransport->isPlaying();
         const float bpm = mTransport ? mTransport->getBPM() : 120.0f;
         char countText[128];
         snprintf(countText, sizeof(countText),
                  "Modules: %d | Cables: %d | %s | %.1f BPM",
                  static_cast<int>(mModules.size()),
                  static_cast<int>(mConnections.size()),
                  playing ? "Playing" : "Stopped",
                  bpm);
         drawText(renderer, 10.0f, textBaselineFromTop(renderer, dock - 18.0f),
                  countText, UITheme::kTextSecondary, 10.0f);
      }


   } // namespace wasm
} // namespace bespoke
