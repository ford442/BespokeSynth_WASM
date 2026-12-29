// Panel widgets and themes: a ParamDescriptor's widget hint decides what SliderPanelModule draws
// and how the pointer reads it, with hit tests and drawing sharing the cells; the theme presets
// change UITheme in place, and the category colours stay apart for colour-blind users.
#include "test_common.h"
#include "BespokeWasm/SliderPanelModule.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/modules/AdapterPanels.h"
#include "BespokeWasm/Theme.h"
#include "RecordingRenderer.h"

namespace
{
   SliderPanelModule* panelOf(ModuleCanvas& canvas, int id)
   {
      return dynamic_cast<SliderPanelModule*>(canvas.getModule(id));
   }

   bool rectsOverlap(const SliderPanelModule::Cell& a, const SliderPanelModule::Cell& b)
   {
      return a.x < b.x + b.w - 0.01f && b.x < a.x + a.w - 0.01f && a.y < b.y + b.h - 0.01f && b.y < a.y + a.h - 0.01f;
   }

   void testKnobGrid()
   {
      ModuleCanvas canvas;
      const int id = canvas.createModule("compressor", 100, 100);
      SliderPanelModule* panel = panelOf(canvas, id);
      TEST("The compressor is a generated panel", panel != nullptr);
      if (!panel)
         return;
      const auto& cells = panel->cells();
      bool allKnobs = cells.size() == 6;
      bool inside = true;
      bool apart = true;
      for (size_t i = 0; i < cells.size(); ++i)
      {
         allKnobs = allKnobs && cells[i].widget == ParamWidget::Knob;
         inside = inside && cells[i].x >= SliderPanelModule::kSidePad - 0.01f &&
                  cells[i].x + cells[i].w <= panel->getWidth() - SliderPanelModule::kSidePad + 0.01f &&
                  cells[i].y + cells[i].h <= panel->getHeight();
         for (size_t j = i + 1; j < cells.size(); ++j)
            apart = apart && !rectsOverlap(cells[i], cells[j]);
      }
      TEST("Six knob hints make six knob cells", allKnobs);
      TEST("The cells stay inside the panel and do not overlap", inside && apart);
      TEST("Knobs fill a grid: three across, two rows",
           cells.size() == 6 && cells[0].y == cells[2].y && cells[3].y == cells[0].y + SliderPanelModule::kKnobCellHeight &&
           cells[1].x > cells[0].x && cells[3].x == cells[0].x);

      // Hit tests and drawing share the cells.
      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, cx = 0.0f, cy = 0.0f, radius = 0.0f;
      const bool hasRect = panel->controlRect("ratio", x, y, w, h);
      const bool hasKnob = panel->controlKnob("ratio", cx, cy, radius);
      TEST("controlRect is the knob's cell", hasRect && x == panel->getX() + cells[1].x && y == panel->getY() + cells[1].y &&
                                             w == cells[1].w && h == cells[1].h);
      TEST("The knob sits in its cell", hasKnob && cx > x && cx < x + w && cy - radius >= y && cy + radius < y + h);
      TEST("A point on the knob names its control", panel->controlNameAt(cx, cy) == "ratio");

      RecordingRenderer recorder;
      panel->render(recorder, 0.0f, 0.0f, 1.0f);
      const auto* firstKnob = recorder.firstQuad(ShaderKind::KnobHighlight);
      float firstX = 0.0f, firstY = 0.0f, firstR = 0.0f;
      panel->controlKnob("threshold", firstX, firstY, firstR);
      TEST("Each knob is drawn where it is hit",
           recorder.countQuads(ShaderKind::KnobHighlight) == 6 && recorder.countQuads(ShaderKind::SliderTrack) == 0 &&
           firstKnob && std::fabs(firstKnob->x - (firstX - firstR)) < 0.01f && std::fabs(firstKnob->y - (firstY - firstR)) < 0.01f);

      // A click leaves a knob alone; dragging up half the drag range moves it half its range.
      const float before = panel->getControlValue("ratio"); // 4 of 1..20
      panel->handleMouseDown(cx, cy);
      TEST("A click does not move a knob", panel->getControlValue("ratio") == before);
      panel->handleMouseDrag(cx, cy - SliderPanelModule::kKnobDragRange * 0.5f, 0.0f, 0.0f);
      TEST("Dragging up turns it up", std::fabs(panel->getControlValue("ratio") - (before + 9.5f)) < 0.01f);
      panel->handleMouseDrag(cx + 500.0f, cy + 1000.0f, 0.0f, 0.0f);
      TEST("It stops at the bottom of its range", panel->getControlValue("ratio") == 1.0f);
      panel->handleMouseUp();
   }

   void testRowsTogglesAndSelectors()
   {
      ModuleCanvas canvas;
      const int id = canvas.createModule("distortion", 100, 100);
      SliderPanelModule* panel = panelOf(canvas, id);
      if (!panel)
      {
         TEST("The distortion is a generated panel", false);
         return;
      }
      // type (selector), clip / preamp / fuzz (knobs), centerInput (toggle), level (knob), oversample (selector).
      const auto& cells = panel->cells();
      TEST("Mixed widgets keep the table's order",
           cells.size() == 7 && cells[0].widget == ParamWidget::Selector && cells[1].widget == ParamWidget::Knob &&
           cells[3].widget == ParamWidget::Knob && cells[4].widget == ParamWidget::Toggle &&
           cells[5].widget == ParamWidget::Knob && cells[6].widget == ParamWidget::Selector);
      TEST("A row widget spans the panel, below the knobs before it",
           cells[4].w == panel->getWidth() - 2.0f * SliderPanelModule::kSidePad && cells[4].h == SliderPanelModule::kRowHeight &&
           cells[4].y >= cells[1].y + SliderPanelModule::kKnobCellHeight);

      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
      panel->controlRect("centerInput", x, y, w, h);
      panel->handleMouseDown(x + 3.0f, y + h * 0.5f);
      panel->handleMouseUp();
      TEST("A click turns a toggle on, wherever it lands", panel->getControlValue("centerInput") == 1.0f);
      panel->handleMouseDown(x + w - 3.0f, y + h * 0.5f);
      panel->handleMouseDrag(x + 3.0f, y + h * 0.5f, 0.0f, 0.0f);
      panel->handleMouseUp();
      TEST("The next click turns it off, and a drag does not flip it again", panel->getControlValue("centerInput") == 0.0f);

      // Seven types: each owns a seventh of the row.
      panel->controlRect("type", x, y, w, h);
      panel->handleMouseDown(x + w * (4.5f / 7.0f), y + h * 0.5f);
      TEST("A selector takes the segment under the pointer", panel->getControlValue("type") == 4.0f);
      panel->handleMouseDrag(x + w + 50.0f, y, 0.0f, 0.0f);
      TEST("...and stops at its last value", panel->getControlValue("type") == 6.0f);
      panel->handleMouseUp();

      RecordingRenderer recorder;
      panel->render(recorder, 0.0f, 0.0f, 1.0f);
      TEST("The panel draws four knobs and one switch", recorder.countQuads(ShaderKind::KnobHighlight) == 4 &&
                                                        recorder.countQuads(ShaderKind::ToggleSwitch) == 1);

      // A panel with no hints is rows, as before: one every kRowStep.
      const int plainId = canvas.createModule("pingpongdelay", 400, 100);
      SliderPanelModule* plain = panelOf(canvas, plainId);
      bool rows = plain != nullptr && plain->cells().size() == 6;
      for (size_t i = 1; rows && i < plain->cells().size(); ++i)
         rows = plain->cells()[i].y == plain->cells()[i - 1].y + SliderPanelModule::kRowStep && plain->cells()[i].h == SliderPanelModule::kRowHeight;
      TEST("An unhinted panel is one row per control", rows && plain->cells()[0].widget == ParamWidget::Selector &&
                                                       plain->cells()[1].widget == ParamWidget::Slider);
      if (plain)
      {
         plain->controlRect("mix", x, y, w, h);
         plain->handleMouseDown(x + w * 0.25f, y + 2.0f);
         plain->handleMouseUp();
         TEST("A slider takes the value under the pointer", std::fabs(plain->getControlValue("mix") - 0.25f) < 0.001f);
      }
   }

   void testXYPad()
   {
      ModuleCanvas canvas;
      const int id = canvas.createModule("panner", 100, 100);
      SliderPanelModule* panel = panelOf(canvas, id);
      if (!panel)
      {
         TEST("The panner is a generated panel", false);
         return;
      }
      const auto& cells = panel->cells();
      TEST("An XY hint makes one pad for two controls", cells.size() == 1 && cells[0].widget == ParamWidget::XY &&
                                                        cells[0].w == cells[0].h && cells[0].specY == cells[0].spec + 1);
      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
      const bool both = panel->controlRect("pan", x, y, w, h) && panel->controlRect("gain", gx, gy, gw, gh);
      TEST("Both controls answer with the pad's rect", both && x == gx && y == gy && w == gw && h == gh);
      panel->handleMouseDown(x + w * 0.75f, y + h * 0.25f);
      TEST("The pad sets one control across and the other up",
           std::fabs(panel->getControlValue("pan") - 0.75f) < 0.001f && std::fabs(panel->getControlValue("gain") - 0.75f) < 0.001f);
      panel->handleMouseDrag(x - 20.0f, y + h + 20.0f, 0.0f, 0.0f);
      panel->handleMouseUp();
      TEST("Dragging off the pad stops at its edges",
           panel->getControlValue("pan") == 0.0f && panel->getControlValue("gain") == 0.0f);
      TEST("The pad still fits the panel", cells[0].y + cells[0].h + SliderPanelModule::kXYCaptionHeight <= panel->getHeight());
   }

   // --- Themes --------------------------------------------------------------------------------

   struct Lab
   {
      float l, a, b;
   };

   float linear(float c)
   {
      return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
   }

   /** CIE Lab of a colour as someone with the deficiency of matrix `m` (linear RGB to linear RGB) sees it. */
   Lab seenAs(const Color& color, const float m[3][3])
   {
      const float in[3] = { linear(color.r), linear(color.g), linear(color.b) };
      float rgb[3];
      for (int i = 0; i < 3; ++i)
         rgb[i] = std::clamp(m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2], 0.0f, 1.0f);
      const float x = (0.4124f * rgb[0] + 0.3576f * rgb[1] + 0.1805f * rgb[2]) / 0.95047f;
      const float y = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
      const float z = (0.0193f * rgb[0] + 0.1192f * rgb[1] + 0.9505f * rgb[2]) / 1.08883f;
      const auto f = [](float t)
      {
         return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f;
      };
      return { 116.0f * f(y) - 16.0f, 500.0f * (f(x) - f(y)), 200.0f * (f(y) - f(z)) };
   }

   /** The closest two category colours get (CIE76 distance) under normal vision and three deficiencies. */
   float closestCategories()
   {
      // Machado, Oliveira and Fernandes (2009), severity 1: protanopia, deuteranopia, tritanopia.
      static const float kVision[4][3][3] = {
         { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
         { { 0.152286f, 1.052583f, -0.204868f }, { 0.114503f, 0.786281f, 0.099216f }, { -0.003882f, -0.048116f, 1.051998f } },
         { { 0.367322f, 0.860646f, -0.227968f }, { 0.280085f, 0.672501f, 0.047413f }, { -0.011820f, 0.042940f, 0.968881f } },
         { { 1.255528f, -0.076749f, -0.178779f }, { -0.078411f, 0.930809f, 0.147602f }, { 0.004733f, 0.691367f, 0.303900f } },
      };
      const ModuleCategory categories[] = { ModuleCategory::Instrument, ModuleCategory::NoteEffect, ModuleCategory::Synth,
                                            ModuleCategory::AudioEffect, ModuleCategory::Modulator, ModuleCategory::Pulse,
                                            ModuleCategory::Other };
      float closest = 1.0e9f;
      for (const auto& vision : kVision)
      {
         for (size_t i = 0; i < 7; ++i)
         {
            for (size_t j = i + 1; j < 7; ++j)
            {
               const Lab a = seenAs(categoryColor(categories[i]), vision);
               const Lab b = seenAs(categoryColor(categories[j]), vision);
               closest = std::min(closest, std::sqrt((a.l - b.l) * (a.l - b.l) + (a.a - b.a) * (a.a - b.a) + (a.b - b.b) * (a.b - b.b)));
            }
         }
      }
      return closest;
   }

   bool same(const Color& a, const Color& b)
   {
      return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
   }

   void testThemes()
   {
      const Color darkCanvas = UITheme::kCanvasBg;
      TEST("Dark is the theme a page starts with", activeThemePreset() == ThemePreset::Dark);
      const float dark = closestCategories();
      printf("  closest category colours, Dark: dE %.1f\n", dark);
      TEST("Dark category colours stay apart with any colour vision", dark > 15.0f);

      RuntimeTheme theme;
      theme.setPreset(ThemePreset::HighContrast);
      const float contrast = closestCategories();
      printf("  closest category colours, High contrast: dE %.1f\n", contrast);
      TEST("High contrast is black with white text and heavier borders",
           activeThemePreset() == ThemePreset::HighContrast && same(UITheme::kCanvasBg, Color(0.0f, 0.0f, 0.0f, 1.0f)) &&
           same(UITheme::kTextPrimary, Color(1.0f, 1.0f, 1.0f, 1.0f)) && themeBorderWidth() == 2.0f);
      TEST("High contrast category colours stay apart with any colour vision", contrast > 15.0f);

      theme.setPreset(ThemePreset::ClassicBespoke);
      TEST("Classic Bespoke changes the canvas and the category colours",
           !same(UITheme::kCanvasBg, darkCanvas) && UITheme::kCatSynth.g > UITheme::kCatSynth.r && themeBorderWidth() == 1.0f);

      // A drawn module follows the theme without being rebuilt.
      ModuleCanvas canvas;
      const int id = canvas.createModule("lfo", 100, 100);
      RecordingRenderer classic;
      canvas.getModule(id)->render(classic, 0.0f, 0.0f, 1.0f);
      bool bodyInTheme = false;
      for (size_t i = 0; i + 1 < classic.calls.size(); ++i)
         bodyInTheme = bodyInTheme || (classic.calls[i].op == "roundedRect" && classic.calls[i + 1].op == "fill" &&
                                       same(classic.calls[i + 1].color, UITheme::kModuleBody));
      TEST("Modules draw with the active theme", bodyInTheme);

      // A single slot on top of a preset, kept across a preset change, dropped by reset.
      const Color pink(1.0f, 0.2f, 0.6f, 1.0f);
      theme.setColor(ThemeColorId::CanvasBg, pink);
      TEST("One slot can be overridden", same(UITheme::kCanvasBg, pink) && same(theme.resolve(ThemeColorId::CanvasBg), pink));
      theme.setPreset(ThemePreset::Dark);
      TEST("The override stays on top of another preset", same(UITheme::kCanvasBg, pink) && same(UITheme::kModuleBody, Color(0.16f, 0.16f, 0.18f, 0.95f)));
      theme.reset();
      TEST("Reset drops the overrides and keeps the preset", same(UITheme::kCanvasBg, darkCanvas) && activeThemePreset() == ThemePreset::Dark);
      theme.setColor(static_cast<ThemeColorId>(999), pink);
      TEST("A slot out of range is ignored", same(UITheme::kCanvasBg, darkCanvas) && themeColor(static_cast<ThemeColorId>(999)) == nullptr);

      // Title text is whichever of black and white reads on the bar.
      const Color onYellow = readableTextOn(UITheme::kCatModulator);
      const Color onBlue = readableTextOn(UITheme::kCatInstrument);
      TEST("Titles are dark on a light bar and light on a dark one", onYellow.r < 0.2f && onBlue.r > 0.8f);
   }

   void testTitleIsCentred()
   {
      ModuleCanvas canvas;
      const int id = canvas.createModule("lfo", 100, 100);
      RecordingRenderer recorder;
      canvas.getModule(id)->render(recorder, 0.0f, 0.0f, 1.0f);
      const RecordingRenderer::Call* title = nullptr;
      for (const auto& call : recorder.calls)
      {
         if (call.op == "text" && call.text == "LFO")
            title = &call;
      }
      // The baseline of text centred on the bar's middle line (ModuleCanvasHelpers).
      const float middle = 100.0f + Module::kTitleBarHeight * 0.5f;
      TEST("A module title is centred in its bar",
           title && std::fabs(title->y - textBaselineCentered(middle, UITheme::kTitleFontSize)) < 0.01f);
   }
}

namespace
{
   void testFilterCurveEditor()
   {
      ModuleCanvas canvas;
      canvas.setViewTransform(0.0f, 0.0f, 1.0f);
      const int id = canvas.createModule("filter", 100, 100);
      auto* filter = dynamic_cast<FilterModule*>(canvas.getModule(id));
      TEST("The filter has its own panel", filter != nullptr);
      if (!filter)
         return;
      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, px = 0.0f, py = 0.0f;
      filter->curveRect(x, y, w, h);
      filter->curvePoint(px, py);
      TEST("The curve and its point are inside the panel",
           x >= filter->getX() && x + w <= filter->getX() + filter->getWidth() && y + h <= filter->getY() + filter->getHeight() &&
           px >= x && px <= x + w && py >= y && py <= y + h);

      // The point is drawn where it is grabbed.
      RecordingRenderer recorder;
      filter->render(recorder, 0.0f, 0.0f, 1.0f);
      bool drawnAtPoint = false;
      for (const auto& call : recorder.calls)
         drawnAtPoint = drawnAtPoint || (call.op == "circle" && std::fabs(call.x - px) < 0.01f && std::fabs(call.y - py) < 0.01f);
      TEST("The point is drawn where it is hit", drawnAtPoint);

      TEST("A press on the curve away from the point is still the cutoff control",
           !filter->handleMouseDown(x + 2.0f, y + 2.0f) && filter->controlNameAt(x + 2.0f, y + 2.0f) == "cutoff");
      TEST("A press on the point grabs it", filter->handleMouseDown(px + 1.0f, py - 1.0f));
      // Three quarters across 20 Hz .. 20 kHz by ratio, half way up the reachable height.
      filter->handleMouseDrag(x + w * 0.75f, y + h * 0.5f, 0.0f, 0.0f);
      TEST("Across sets the cutoff by ratio, up the resonance",
           std::fabs(filter->getControlValue("cutoff") - 20.0f * std::pow(1000.0f, 0.75f)) < 1.0f &&
           std::fabs(filter->getControlValue("resonance") - 0.5f) < 0.001f);
      filter->handleMouseDrag(x - 50.0f, y - 50.0f, 0.0f, 0.0f);
      filter->handleMouseUp();
      TEST("The point stops at the ends of both ranges",
           filter->getControlValue("cutoff") == 20.0f && filter->getControlValue("resonance") == 1.0f);

      // Through the canvas the drag is one undo step and reaches the engine's params.
      canvas.setModuleControlValue(id, "cutoff", 1000.0f);
      canvas.setModuleControlValue(id, "resonance", 0.5f);
      const int depth = canvas.undoDepth();
      filter->curvePoint(px, py);
      const float top = 40.0f; // the canvas starts under its toolbar
      canvas.onMouseDown(px, py + top, 0);
      canvas.onMouseMove(px + 20.0f, py + top - 4.0f, px, py + top);
      canvas.onMouseUp(px + 20.0f, py + top - 4.0f, 0);
      TEST("Dragging the point on the canvas is one undoable edit",
           canvas.getModule(id)->getControlValue("cutoff") > 1000.0f && canvas.undoDepth() == depth + 1);
      canvas.undo();
      TEST("Undo puts cutoff and resonance back",
           std::fabs(canvas.getModule(id)->getControlValue("cutoff") - 1000.0f) < 0.01f &&
           std::fabs(canvas.getModule(id)->getControlValue("resonance") - 0.5f) < 0.001f);
   }

   void testAdsrEditor()
   {
      ModuleCanvas canvas;
      const int id = canvas.createModule("adsr", 100, 100);
      auto* adsr = dynamic_cast<AdsrModule*>(canvas.getModule(id));
      TEST("The ADSR has its own panel", adsr != nullptr);
      if (!adsr)
         return;
      float xs[5], ys[5], gx = 0.0f, gy = 0.0f, gw = 0.0f, gh = 0.0f;
      adsr->graphRect(gx, gy, gw, gh);
      adsr->graphPoints(xs, ys);
      bool ordered = xs[0] == gx && xs[4] <= gx + gw;
      for (int i = 1; i < 5; ++i)
         ordered = ordered && xs[i] > xs[i - 1];
      TEST("The envelope runs left to right inside its box, with every handle apart", ordered && ys[1] < ys[2] && ys[2] == ys[3]);
      // The graph starts below the Gate port's row, so no label is drawn over it.
      TEST("The editor is clear of the port labels", gy > adsr->portWorldY(1) + Module::kPortRadius &&
                                                     gy + gh < adsr->getY() + adsr->getHeight());

      // Each stretch names the control that shapes it, and each control has a place for a cable to land.
      const float midY = gy + gh * 0.5f;
      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
      TEST("Each stretch of the envelope is its control",
           adsr->controlNameAt((xs[0] + xs[1]) * 0.5f, midY) == "attack" && adsr->controlNameAt((xs[1] + xs[2]) * 0.5f, midY) == "decay" &&
           adsr->controlNameAt((xs[2] + xs[3]) * 0.5f, midY) == "sustain" && adsr->controlNameAt((xs[3] + xs[4]) * 0.5f, midY) == "release");
      TEST("Every control has a rect", adsr->controlRect("attack", x, y, w, h) && adsr->controlRect("decay", x, y, w, h) &&
                                       adsr->controlRect("sustain", x, y, w, h) && adsr->controlRect("release", x, y, w, h) &&
                                       adsr->controlRect("legato", x, y, w, h));

      RecordingRenderer recorder;
      adsr->render(recorder, 0.0f, 0.0f, 1.0f);
      int handles = 0;
      for (const auto& call : recorder.calls)
      {
         for (const int point : { 1, 2, 4 })
            handles += call.op == "circle" && std::fabs(call.x - xs[point]) < 0.01f && std::fabs(call.y - ys[point]) < 0.01f ? 1 : 0;
      }
      TEST("The three handles are drawn where they are grabbed (fill and outline)", handles == 6);

      TEST("A press between the handles is not a grab", !adsr->handleMouseDown((xs[2] + xs[3]) * 0.5f, ys[2] - 12.0f));
      const float attack = adsr->getControlValue("attack");
      TEST("The attack handle can be grabbed", adsr->handleMouseDown(xs[1], ys[1]));
      adsr->handleMouseDrag(xs[1] + 10.0f, ys[1] + 30.0f, 0.0f, 0.0f);
      adsr->handleMouseUp();
      TEST("Dragging it right lengthens the attack and nothing else",
           adsr->getControlValue("attack") > attack * 2.0f && adsr->getControlValue("sustain") == 0.7f &&
           adsr->getControlValue("decay") == 120.0f);

      adsr->graphPoints(xs, ys);
      adsr->handleMouseDown(xs[2], ys[2]);
      adsr->handleMouseDrag(xs[2] - 6.0f, ys[0] - (ys[0] - ys[1]) * 0.25f, 0.0f, 0.0f);
      adsr->handleMouseUp();
      TEST("The middle handle sets decay across and sustain up",
           adsr->getControlValue("decay") < 120.0f && std::fabs(adsr->getControlValue("sustain") - 0.25f) < 0.001f);

      adsr->graphPoints(xs, ys);
      adsr->handleMouseDown(xs[4], ys[4]);
      adsr->handleMouseDrag(gx + gw + 200.0f, ys[4], 0.0f, 0.0f);
      adsr->handleMouseUp();
      adsr->graphPoints(xs, ys);
      TEST("The release handle stops at the top of its range, still inside the box",
           std::fabs(adsr->getControlValue("release") - 4000.0f) < 0.5f && xs[4] <= gx + gw + 0.01f);

      // While it plays, a dot shows where the envelope is: half way down the decay here.
      adsr->setLivePhase(0.375f);
      RecordingRenderer live;
      adsr->render(live, 0.0f, 0.0f, 1.0f);
      bool dot = false;
      for (const auto& call : live.calls)
      {
         dot = dot || (call.op == "circle" && std::fabs(call.x - (xs[1] + xs[2]) * 0.5f) < 0.01f &&
                       std::fabs(call.y - (ys[1] + ys[2]) * 0.5f) < 0.01f);
      }
      TEST("A playing envelope shows its position on the shape", dot && live.count("circle") == recorder.count("circle") + 1);
   }

   // #185: drag a band's point on the EQ curve.
   void testEqCurvePoints()
   {
      constexpr float kTop = 40.0f;
      ModuleCanvas canvas;
      canvas.setViewTransform(0.0f, 0.0f, 1.0f);
      const int id = canvas.createModule("eq", 100.0f, 100.0f);
      canvas.clearUndoHistory();
      auto* eq = dynamic_cast<EqModule*>(canvas.getModule(id));
      TEST("The EQ is a panel with a curve", eq != nullptr);
      if (!eq)
         return;
      float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f, px = 0.0f, py = 0.0f;
      eq->curveRect(cx, cy, cw, ch);
      eq->bandPoint(1, px, py);
      TEST("A flat band's point sits on the middle line at its frequency",
           std::fabs(py - (cy + ch * 0.5f)) < 0.01f &&
           std::fabs(px - (cx + cw * std::log(500.0f / 20.0f) / std::log(1000.0f))) < 0.01f);
      TEST("The point names its band's gain", eq->controlNameAt(px, py) == "midGain");

      // To 1 kHz (half way along is 632 Hz) and +9 dB (a quarter of the way down).
      const float toX = cx + cw * std::log(1000.0f / 20.0f) / std::log(1000.0f);
      const float toY = cy + ch * 0.25f;
      canvas.onMouseDown(px + 2.0f, py + kTop + 2.0f, 0); // the grab offset is kept
      canvas.onMouseMove(toX + 2.0f, toY + kTop + 2.0f, px + 2.0f, py + kTop + 2.0f);
      canvas.onMouseUp(toX + 2.0f, toY + kTop + 2.0f, 0);
      TEST("Dragging a point sets frequency across and gain up",
           std::fabs(eq->getControlValue("midFreq") - 1000.0f) < 1.0f &&
           std::fabs(eq->getControlValue("midGain") - 9.0f) < 0.05f);
      TEST("...as one undo step", canvas.undoDepth() == 1);
      canvas.undo();
      TEST("...which puts both back",
           eq->getControlValue("midFreq") == 500.0f && eq->getControlValue("midGain") == 0.0f);

      // Past the edges: each band stops at its own range.
      eq->bandPoint(0, px, py);
      eq->handleMouseDown(px, py);
      eq->handleMouseDrag(px + 1000.0f, py - 1000.0f, 0.0f, 0.0f);
      eq->handleMouseUp();
      TEST("A point stops at its band's limits",
           eq->getControlValue("lowFreq") == 1000.0f && eq->getControlValue("lowGain") == 18.0f);
      TEST("A press on the curve away from the points is left to the canvas",
           !eq->handleMouseDown(cx + cw * 0.05f, cy + 4.0f));
   }

   float luminance(const Color& c)
   {
      const auto linear = [](float v)
      {
         return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
      };
      return 0.2126f * linear(c.r) + 0.7152f * linear(c.g) + 0.0722f * linear(c.b);
   }

   float contrastRatio(const Color& a, const Color& b)
   {
      const float high = std::max(luminance(a), luminance(b));
      const float low = std::min(luminance(a), luminance(b));
      return (high + 0.05f) / (low + 0.05f);
   }

   // #185: a row's text is on the module body, never on the fill, and reads at 4.5:1 in every theme.
   void testPanelTextContrast()
   {
      RuntimeTheme theme;
      for (int preset = 0; preset < static_cast<int>(ThemePreset::Count); ++preset)
      {
         theme.setPreset(static_cast<ThemePreset>(preset));
         const Color& body = UITheme::kModuleBody;
         const Color& canvas = UITheme::kCanvasBg;
         const Color shown(body.r * body.a + canvas.r * (1.0f - body.a), body.g * body.a + canvas.g * (1.0f - body.a),
                           body.b * body.a + canvas.b * (1.0f - body.a), 1.0f);
         const float label = contrastRatio(UITheme::kTextPrimary, shown);
         const float value = contrastRatio(UITheme::kTextValue, shown);
         const float hint = contrastRatio(UITheme::kTextSecondary, shown);
         printf("  theme %d contrast: label %.1f, value %.1f, hint %.1f\n", preset, label, value, hint);
         TEST(("Panel text reads at 4.5:1 in theme " + std::to_string(preset)).c_str(),
              label >= 4.5f && value >= 4.5f && hint >= 4.5f);
      }
      theme.setPreset(ThemePreset::Dark);

      bool buttons = true;
      for (int step = 0; step <= 100; ++step)
      {
         const float grey = static_cast<float>(step) / 100.0f;
         const Color fill(grey, grey, grey, 1.0f);
         buttons = buttons && contrastRatio(textOnFill(fill), fill) >= 4.5f;
      }
      TEST("Text on a button reads at 4.5:1 whatever its fill", buttons);
   }

   /** The module of `type` on `canvas` (the persistent ones are there already). */
   int moduleOfType(ModuleCanvas& canvas, const std::string& type)
   {
      if (type == "transport")
         return canvas.getTransport()->getId();
      if (type == "scale")
         return canvas.getScale()->getId();
      return canvas.createModule(type, 400.0f, 100.0f);
   }

   // #185: for every module type, controlRect is the row as drawn, a slider's name and value are
   // above its track, and a modulation mark stays inside the control's rect.
   void testEveryPanelMatchesItsRows()
   {
      constexpr float kTop = 40.0f; // the canvas title bar at view (0, 0, 1)
      std::string badRow, badText, badName, badMark;
      int panels = 0, marks = 0, rings = 0;
      for (const auto& info : WasmModuleAdapterRegistry::instance().registeredTypes())
      {
         ModuleCanvas canvas;
         canvas.setViewTransform(0.0f, 0.0f, 1.0f);
         const int lfo = canvas.createModule("lfo", 0.0f, 100.0f);
         const int id = moduleOfType(canvas, info.type);
         SliderPanelModule* panel = panelOf(canvas, id);
         if (!panel)
         {
            if (info.type != "comment" && info.type != "script")
               badRow = info.type + " is not a slider panel";
            continue;
         }
         ++panels;

         RecordingRenderer drawn;
         panel->render(drawn, 0.0f, 0.0f, 1.0f);
         for (const auto& cell : panel->cells())
         {
            const float x = panel->getX() + cell.x;
            const float y = panel->getY() + cell.y;
            const std::string name = panel->controlNameAt(x + cell.w * 0.5f, y + cell.h * 0.5f);
            float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
            float tx = 0.0f, ty = 0.0f, tw = 0.0f, th = 0.0f;
            const bool same = !name.empty() && panel->controlRect(name, rx, ry, rw, rh) && rx == x && ry == y &&
                              rw == cell.w && rh == cell.h && panel->controlTrack(name, tx, ty, tw, th) &&
                              tx >= x - 0.01f && ty >= y - 0.01f && tx + tw <= x + cell.w + 0.01f &&
                              ty + th <= y + cell.h + 0.01f;
            if (!same || y + cell.h > panel->getY() + panel->getHeight() ||
                x + cell.w > panel->getX() + panel->getWidth())
               badRow = info.type + " " + name;
            if (cell.widget != ParamWidget::Slider && cell.widget != ParamWidget::Selector)
               continue;
            // The row's text is all above the track, so neither the fill nor the thumb covers it.
            int texts = 0;
            for (const auto& call : drawn.calls)
            {
               if (call.op != "text" || call.x < x - 0.5f || call.x > x + cell.w || call.y < y || call.y > y + cell.h)
                  continue;
               ++texts;
               if (call.y > y + SliderPanelModule::kTrackTop)
                  badText = info.type + " " + name;
            }
            if (texts != 2)
               badText = info.type + " " + name + " draws " + std::to_string(texts) + " texts";
         }

         // Every name the pointer can find has a rect; a control without a row is under the point.
         for (float py = panel->getY() + Module::kTitleBarHeight; py < panel->getY() + panel->getHeight(); py += 3.0f)
         {
            for (float px = panel->getX() + 1.0f; px < panel->getX() + panel->getWidth(); px += 3.0f)
            {
               const std::string name = panel->controlNameAt(px, py);
               if (name.empty())
                  continue;
               float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
               bool isRow = false;
               for (const auto& cell : panel->cells())
                  isRow = isRow || panel->controlNameAt(panel->getX() + cell.x + cell.w * 0.5f,
                                                        panel->getY() + cell.y + cell.h * 0.5f) == name;
               if (!panel->controlRect(name, rx, ry, rw, rh) ||
                   (!isRow && (px < rx - 1.0f || px > rx + rw + 1.0f || py < ry - 1.0f || py > ry + rh + 1.0f)))
                  badName = info.type + " " + name;
            }
         }

         // A modulation cable onto each control in turn: the range bar and the set-value tick.
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(info.type);
         for (const ParamDescriptor& param : adapter->paramTable())
         {
            float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
            if (!panel->controlRect(param.name, rx, ry, rw, rh) || !canvas.connectModulation(lfo, 0, id, param.name, 0.5f))
               continue;
            RecordingRenderer recorder;
            canvas.render(recorder, 1600, 1200);
            for (size_t i = 0; i + 1 < recorder.calls.size(); ++i)
            {
               const auto& call = recorder.calls[i];
               // A knob's mark is a ring of short lines in the cable's colour.
               float cx = 0.0f, cy = 0.0f, radius = 0.0f;
               if (call.op == "line" && panel->controlKnob(param.name, cx, cy, radius) &&
                   std::fabs(std::hypot(call.x - cx, call.y - kTop - cy) - (radius + Module::kKnobRingGap)) < 0.01f)
               {
                  ++rings;
                  for (const float end : { 0.0f, 1.0f })
                  {
                     const float px = call.x + call.w * end;
                     const float py = call.y + call.h * end - kTop;
                     if (px < rx || px > rx + rw || py < ry || py > ry + rh)
                        badMark = info.type + " " + param.name + " (ring)";
                  }
               }
               const Color& c = recorder.calls[i + 1].color;
               const bool range = std::fabs(c.r - 0.5f) < 0.01f && std::fabs(c.g - 0.9f) < 0.01f && std::fabs(c.b - 0.4f) < 0.01f;
               if (call.op != "rect" || recorder.calls[i + 1].op != "fill" || !range)
                  continue;
               ++marks;
               if (call.x < rx - 0.5f || call.x + call.w > rx + rw + 1.5f || call.y < ry + kTop - 0.5f ||
                   call.y + call.h > ry + rh + kTop + 0.5f)
                  badMark = info.type + " " + param.name;
            }
            canvas.undo();
         }
      }
      const int types = static_cast<int>(WasmModuleAdapterRegistry::instance().registeredTypes().size());
      TEST("Every control module is a slider panel", panels == types - 2); // comment and script are text
      TEST(("controlRect is the drawn row " + badRow).c_str(), badRow.empty());
      TEST(("A row's name and value sit above its track " + badText).c_str(), badText.empty());
      TEST(("Every control under the pointer has a rect " + badName).c_str(), badName.empty());
      TEST(("A modulation mark stays inside its control " + badMark).c_str(), badMark.empty() && marks > 100 && rings > 100);
   }
}

void test_panel_widgets()
{
   printf("\n=== Panel widgets and themes ===\n");
   testKnobGrid();
   testRowsTogglesAndSelectors();
   testXYPad();
   testThemes();
   testTitleIsCentred();
   testFilterCurveEditor();
   testAdsrEditor();
   testEqCurvePoints();
   testPanelTextContrast();
   testEveryPanelMatchesItsRows();
}
