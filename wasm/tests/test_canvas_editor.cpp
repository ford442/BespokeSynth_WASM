// Canvas editor v2: the batched renderer's headroom (vertex growth/cap, SDF shapes, one-quad grid,
// culling) and the editing surface (z-order, cable hit test, selection, clipboard, context menu,
// rename / minimize / bypass, comments, find, spawn menu scrolling, zoom anchor).
#include "BespokeWasm/BatchedRenderer2D.h"
#include "BespokeWasm/ModuleCanvasHelpers.h"
#include "BespokeWasm/WidgetPainter.h"
#include "RecordingRenderer.h"
#include "test_common.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <string>

namespace
{
   /** A BatchedRenderer2D with every pipeline and no GPU: frames are recorded and dropped. */
   class HeadlessBatchedRenderer : public BatchedRenderer2D
   {
   public:
      bool sdfShapes = true;
      bool aaStroke = true;
      bool sdfText = false;
      uint32_t submittedVertices = 0;
      uint32_t peakBufferVertices = 0;

      RendererBackendType getBackendType() const override { return RendererBackendType::WebGL2; }
      bool initialize() override { return true; }

   protected:
      bool hasPipeline(BatchPipeline pipeline) const override
      {
         if (pipeline == BatchPipeline::AaStroke)
            return aaStroke;
         return sdfShapes || (pipeline != BatchPipeline::SdfShape && pipeline != BatchPipeline::DotGrid);
      }
      bool sdfTextAvailable() const override { return sdfText; }
      void submitFrame() override
      {
         submittedVertices = static_cast<uint32_t>(frameVertices().size());
         peakBufferVertices = std::max(peakBufferVertices, bufferCapacityFor(submittedVertices));
         uint32_t covered = 0;
         for (const BatchDrawCall& call : frameDrawCalls())
            covered += call.vertexCount;
         // Every draw is whole triangles and stays inside what was recorded.
         for (const BatchDrawCall& call : frameDrawCalls())
         {
            if (call.vertexCount % 3 != 0 || call.firstVertex + call.vertexCount > submittedVertices)
               badDraws++;
         }
         coveredVertices = covered;
      }

   public:
      uint32_t coveredVertices = 0;
      int badDraws = 0;
   };

   size_t countPipeline(const HeadlessBatchedRenderer& renderer, BatchPipeline pipeline)
   {
      size_t vertices = 0;
      for (const BatchDrawCall& call : renderer.frameDrawCalls())
         vertices += call.pipeline == pipeline ? call.vertexCount : 0;
      return vertices;
   }

   bool drewText(const RecordingRenderer& renderer, const std::string& text)
   {
      for (const auto& call : renderer.calls)
         if (call.op == "text" && call.text.find(text) != std::string::npos)
            return true;
      return false;
   }

   // Screen point of a world point at offset (0, 0), scale 1: the canvas starts under the 40 px title bar.
   constexpr float kTop = 40.0f;
}

static void test_batched_renderer_headroom()
{
   printf("\n=== Batched renderer headroom ===\n");

   HeadlessBatchedRenderer renderer;
   renderer.beginFrame(800, 600, 1.0f);
   renderer.fillColor(Color(1, 0, 0, 1));
   renderer.roundedRect(10, 10, 100, 40, 6);
   renderer.fill();
   renderer.strokeColor(Color(0, 1, 0, 1));
   renderer.circle(200, 200, 20);
   renderer.stroke();
   renderer.endFrame();
   TEST("A filled rounded rect and a stroked circle are two SDF quads",
        renderer.frameStats().sdfShapes == 2 && countPipeline(renderer, BatchPipeline::SdfShape) == 12);

   // Strokes: one quad per segment for fs_aa_stroke, widened by a 1px fringe, v the offset from
   // the centre line and shape.x the half width; without the pipeline (or in wireframe) hard quads.
   const auto strokeQuad = [](HeadlessBatchedRenderer& r, float expectExtent, float expectHalfWidth)
   {
      r.beginFrame(800, 600, 1.0f);
      r.strokeColor(Color(0, 1, 0, 1));
      r.strokeWidth(2.0f);
      r.line(10, 100, 110, 100);
      r.endFrame();
      bool ok = r.frameVertices().size() == 6;
      for (const Vertex2D& v : r.frameVertices())
      {
         ok = ok && std::fabs(std::fabs(v.y - 100.0f) - expectExtent) < 1e-4f;
         ok = ok && (expectHalfWidth == 0.0f || (std::fabs(std::fabs(v.v) - expectExtent) < 1e-4f &&
                                                 std::fabs(v.shape[0] - expectHalfWidth) < 1e-4f));
      }
      return ok;
   };
   TEST("A 2px stroke is an fs_aa_stroke quad with a 1px fringe",
        strokeQuad(renderer, 2.0f, 1.0f) && countPipeline(renderer, BatchPipeline::AaStroke) == 6);
   {
      HeadlessBatchedRenderer hard;
      hard.aaStroke = false;
      TEST("Without fs_aa_stroke a stroke is a hard quad", strokeQuad(hard, 1.0f, 0.0f) &&
                                                           countPipeline(hard, BatchPipeline::Solid) == 6);
      HeadlessBatchedRenderer wireframe;
      wireframe.setDebugMode(WebGLDebugMode::Wireframe);
      TEST("Wireframe debug keeps hard 1px strokes", strokeQuad(wireframe, 0.5f, 0.0f) &&
                                                     countPipeline(wireframe, BatchPipeline::Solid) == 6);
   }

   {
      // A cable is one strip: neighbouring segments share their mitred corners, `along` only grows,
      // and the edge stays the same distance from the centre line.
      HeadlessBatchedRenderer strip;
      strip.beginFrame(800, 600, 1.0f);
      const float bend[] = { 100, 100, 200, 100, 200, 200 };
      strip.drawCableStrip(CablePass::Core, { bend, 3, 2.5f, Color(0, 1, 1, 1), 0.0f });
      strip.endFrame();
      const std::vector<Vertex2D>& v = strip.frameVertices();
      bool shared = v.size() == 12;
      for (size_t i = 0; shared && i < 6; ++i)
      {
         // Vertices of the first segment at the corner reappear in the second.
         if (std::fabs(v[i].u - 100.0f) > 0.01f)
            continue;
         bool found = false;
         for (size_t j = 6; j < 12; ++j)
            found = found || (std::fabs(v[i].x - v[j].x) < 1e-3f && std::fabs(v[i].y - v[j].y) < 1e-3f &&
                              std::fabs(v[i].u - v[j].u) < 1e-3f && std::fabs(v[i].v - v[j].v) < 1e-3f);
         shared = found;
      }
      TEST("Cable segments share mitred corners", shared && strip.badDraws == 0);
      TEST("A cable strip carries its half width and length",
           !v.empty() && std::fabs(v[0].shape[0] - 2.5f) < 1e-4f && std::fabs(v[0].shape[1] - 200.0f) < 1e-2f);

      ModuleCanvas scene;
      scene.setViewTransform(0, 0, 1.0f);
      const int a = scene.createModule("oscillator", 50, 150);
      const int b = scene.createModule("gain", 350, 250);
      const int c = scene.createModule("gain", 600, 150);
      scene.connectModules(a, 0, b, 0);
      scene.connectModules(a, 0, c, 0);
      scene.connectModules(b, 0, c, 0);
      strip.beginFrame(1000, 600, 1.0f);
      scene.render(strip, 1000, 600);
      strip.endFrame();
      int glows = 0;
      int cores = 0;
      for (const BatchDrawCall& call : strip.frameDrawCalls())
      {
         glows += call.pipeline == BatchPipeline::CableGlow ? 1 : 0;
         cores += call.pipeline == BatchPipeline::CableCore ? 1 : 0;
      }
      TEST("Every cable of a scene is two draw calls", scene.getConnections().size() >= 3 && glows == 1 && cores == 1);
   }

   renderer.beginFrame(800, 600, 1.0f);
   renderer.save();
   renderer.translate(100, 100);
   renderer.rotate(0.5f);
   renderer.roundedRect(0, 0, 50, 20, 4);
   renderer.fill();
   renderer.restore();
   renderer.endFrame();
   TEST("A rotated rounded rect is tessellated instead",
        renderer.frameStats().sdfShapes == 0 && renderer.frameStats().vertices > 6 && renderer.badDraws == 0);

   HeadlessBatchedRenderer fallback;
   fallback.sdfShapes = false;
   fallback.beginFrame(800, 600, 1.0f);
   fallback.roundedRect(10, 10, 100, 40, 6);
   fallback.fill();
   fallback.drawDotGrid(0, 40, 800, 560, 10, 0, 40, 1);
   fallback.endFrame();
   TEST("Without the SDF pipeline shapes and the grid are tessellated",
        fallback.frameStats().sdfShapes == 0 && fallback.frameStats().vertices > 6 && fallback.badDraws == 0);

   renderer.beginFrame(1920, 1080, 1.0f);
   renderer.drawDotGrid(0, 40, 1920, 1040, 12.5f, 3, 40, 1);
   renderer.endFrame();
   TEST("The canvas grid is one quad at any zoom", countPipeline(renderer, BatchPipeline::DotGrid) == 6 &&
                                                   renderer.frameStats().vertices == 6);

   // Past the old fixed 65,536-vertex buffer: grows and still draws everything.
   renderer.beginFrame(1920, 1080, 1.0f);
   for (int i = 0; i < 20000; ++i)
   {
      renderer.rect(static_cast<float>(i % 1900), static_cast<float>(i % 1000), 3, 3);
      renderer.fill();
   }
   renderer.endFrame();
   // A filled rect is a fan of four triangles around its centre.
   TEST("240,000 vertices are drawn, in a grown buffer",
        renderer.frameStats().vertices == 240000 && renderer.frameStats().droppedVertices == 0 &&
        renderer.coveredVertices == 240000 && renderer.peakBufferVertices >= 240000 && renderer.badDraws == 0);

   // Past the hard ceiling: dropped and counted, never uploaded, triangles stay whole.
   renderer.beginFrame(1920, 1080, 1.0f);
   const uint32_t rects = BatchedRenderer2D::kMaxFrameVertices / 12 + 1000;
   for (uint32_t i = 0; i < rects; ++i)
   {
      renderer.rect(1, 1, 2, 2);
      renderer.fill();
   }
   renderer.endFrame();
   printf("  over the cap: %u vertices, %u dropped, %u draws\n", renderer.frameStats().vertices,
          renderer.frameStats().droppedVertices, renderer.frameStats().drawCalls);
   TEST("Geometry past the frame cap is dropped and counted",
        renderer.frameStats().droppedVertices > 0 &&
        renderer.frameStats().vertices <= BatchedRenderer2D::kMaxFrameVertices &&
        renderer.frameStats().vertices % 3 == 0 && renderer.badDraws == 0);

   TEST("Buffer capacity is a power of two from the initial size",
        BatchedRenderer2D::bufferCapacityFor(0) == BatchedRenderer2D::kInitialBufferVertices &&
        BatchedRenderer2D::bufferCapacityFor(65537) == 131072 &&
        BatchedRenderer2D::bufferCapacityFor(131072) == 131072);

   // Issue #147's case: a big patch zoomed all the way out at 1920x1080.
   ModuleCanvas canvas;
   const char* types[] = { "oscillator", "filter", "gain", "lfo", "adsr", "delay", "reverb", "mixer", "noise", "comment" };
   std::vector<int> ids;
   for (int i = 0; i < 100; ++i)
      ids.push_back(canvas.createModule(types[i % 10], static_cast<float>((i % 10) * 260), static_cast<float>((i / 10) * 300 + 150)));
   for (int i = 0; i + 1 < 100; i += 2)
      canvas.connectModules(ids[static_cast<size_t>(i)], 0, ids[static_cast<size_t>(i + 1)], 0);
   canvas.setViewTransform(0, 0, ModuleCanvas::kMinScale);
   for (const bool sdfText : { false, true })
   {
      HeadlessBatchedRenderer big;
      big.sdfText = sdfText;
      big.beginFrame(1920, 1080, 1.0f);
      canvas.render(big, 1920, 1080);
      big.endFrame();
      const auto stats = canvas.lastRenderStats();
      printf("  100 modules at %.0f%% (%s text): %u vertices, %u draws, %u SDF shapes, %d drawn / %d culled\n",
             ModuleCanvas::kMinScale * 100.0f, sdfText ? "SDF" : "pixel", big.frameStats().vertices,
             big.frameStats().drawCalls, big.frameStats().sdfShapes, stats.modulesDrawn, stats.modulesCulled);
      TEST(sdfText ? "A 100-module patch at minimum zoom fits the frame (SDF text)"
                   : "A 100-module patch at minimum zoom fits the frame (pixel text)",
           big.frameStats().droppedVertices == 0 && stats.modulesDrawn + stats.modulesCulled == 102 &&
           big.badDraws == 0);
   }

   // Culling: far away modules and cables are skipped.
   canvas.setViewTransform(0, 0, 1.0f);
   RecordingRenderer recorder;
   recorder.beginFrame(800, 600, 1.0f, 0.0f);
   canvas.render(recorder, 800, 600);
   const auto culled = canvas.lastRenderStats();
   TEST("Off-screen modules and cables are culled", culled.modulesCulled > 50 && culled.cablesCulled > 20 &&
                                                    culled.modulesDrawn > 0 && culled.cablesDrawn > 0);
}

static void test_canvas_z_order_and_cables()
{
   printf("\n=== Canvas z-order and cable hit test ===\n");
   ModuleCanvas canvas;
   canvas.setViewTransform(0, 0, 1.0f);
   const int a = canvas.createModule("gain", 100, 200);
   const int b = canvas.createModule("gain", 130, 210);
   TEST("A new module is on top", canvas.zOrder().back() == b);
   TEST("Hit test picks the topmost module", canvas.moduleAtScreen(140, 230 + kTop) == b);
   canvas.bringToFront(a);
   TEST("bringToFront raises a module", canvas.zOrder().back() == a && canvas.moduleAtScreen(140, 230 + kTop) == a);

   // Clicking the lower module's visible title bar raises and selects it.
   canvas.bringToFront(b);
   canvas.onMouseDown(105, 205 + kTop, 0);
   canvas.onMouseUp(105, 205 + kTop, 0);
   TEST("Clicking a module raises and selects it",
        canvas.zOrder().back() == a && canvas.selection() == std::vector<int>{ a });
   canvas.clearSelection();

   // Z-order survives a save / load round trip.
   canvas.bringToFront(b);
   const auto order = canvas.zOrder();
   ModuleCanvas loaded;
   loaded.applyStateSnapshot(canvas.createStateSnapshot());
   TEST("Z-order round-trips through the patch", loaded.zOrder().size() == order.size() &&
                                                 loaded.getModule(loaded.zOrder().back())->getX() == 130.0f);

   // A sagging cable is hit on its curve, not on the straight line between its ends.
   ModuleCanvas cables;
   cables.setViewTransform(0, 0, 1.0f);
   const int osc = cables.createModule("oscillator", 50, 150);
   const int gain = cables.createModule("gain", 500, 150);
   cables.connectModules(osc, 0, gain, 0);
   cables.clearUndoHistory();
   const Module* src = cables.getModule(osc);
   const Module* dst = cables.getModule(gain);
   const CableCurve curve(src->portWorldX(true), src->portWorldY(0) + kTop, dst->portWorldX(false),
                          dst->portWorldY(0) + kTop, ModuleCanvas::kCableSag);
   float midX = 0.0f, midY = 0.0f;
   curve.point(0.5f, midX, midY);
   const float straightY = (src->portWorldY(0) + dst->portWorldY(0)) * 0.5f + kTop;
   TEST("The cable sags below the straight line", midY > straightY + 20.0f);
   cables.onMouseDown(midX, straightY, 2);
   cables.onMouseUp(midX, straightY, 2);
   cables.closeContextMenu();
   cables.closeSpawnMenu();
   TEST("Right-click on the straight line misses the cable", cables.getConnections().size() == 1);
   cables.onMouseDown(midX, midY, 2);
   cables.onMouseUp(midX, midY, 2);
   TEST("Right-click on the drawn curve deletes it", cables.getConnections().empty());
   cables.undo();
   TEST("Cable delete is undoable", cables.getConnections().size() == 1);

   // Re-drag a cable from its input end onto another module.
   const int gain2 = cables.createModule("gain", 500, 400);
   cables.clearUndoHistory();
   const Module* dst2 = cables.getModule(gain2);
   cables.onMouseDown(dst->portWorldX(false), dst->portWorldY(0) + kTop, 0);
   cables.onMouseMove(dst2->portWorldX(false), dst2->portWorldY(0) + kTop, dst->portWorldX(false),
                      dst->portWorldY(0) + kTop);
   cables.onMouseUp(dst2->portWorldX(false), dst2->portWorldY(0) + kTop, 0);
   const auto& conns = cables.getConnections();
   TEST("Dragging a cable's input end moves it", conns.size() == 1 && conns[0].destModuleId == gain2);
   cables.undo();
   TEST("Moving a cable is one undo step",
        cables.getConnections().size() == 1 && cables.getConnections()[0].destModuleId == gain);
}

static void test_canvas_selection_and_clipboard()
{
   printf("\n=== Canvas selection and clipboard ===\n");
   ModuleCanvas canvas;
   canvas.setViewTransform(0, 0, 1.0f);
   const int osc = canvas.createModule("oscillator", 100, 200);
   const int filter = canvas.createModule("filter", 320, 200);
   const int gain = canvas.createModule("gain", 540, 200);
   canvas.connectModules(osc, 0, filter, 0);
   canvas.connectModules(filter, 0, gain, 0);
   canvas.clearUndoHistory();

   // Shift-drag on empty canvas: marquee.
   canvas.onMouseDown(80, 180 + kTop, 0, 1);
   canvas.onMouseMove(500, 400 + kTop, 80, 180 + kTop);
   canvas.onMouseUp(500, 400 + kTop, 0);
   auto selected = canvas.selection();
   std::sort(selected.begin(), selected.end());
   TEST("Shift-drag marquee selects the modules it covers", selected == (std::vector<int>{ osc, filter }));

   // Dragging one selected title bar moves the whole selection; one undo puts both back.
   const float oscX = canvas.getModule(osc)->getX();
   const float filterX = canvas.getModule(filter)->getX();
   canvas.onMouseDown(oscX + 20, 205 + kTop, 0);
   canvas.onMouseMove(oscX + 70, 235 + kTop, oscX + 20, 205 + kTop);
   canvas.onMouseUp(oscX + 70, 235 + kTop, 0);
   TEST("Group drag moves every selected module",
        canvas.getModule(osc)->getX() == oscX + 50 && canvas.getModule(filter)->getX() == filterX + 50 &&
        canvas.getModule(gain)->getX() == 540.0f);
   canvas.undo();
   TEST("Group move is one undo step",
        canvas.getModule(osc)->getX() == oscX && canvas.getModule(filter)->getX() == filterX);

   // Shift-click on a title bar toggles selection.
   canvas.setSelection({ osc });
   canvas.onMouseDown(560, 205 + kTop, 0, 1);
   canvas.onMouseUp(560, 205 + kTop, 0);
   TEST("Shift-click on a title bar adds to the selection", canvas.isSelected(osc) && canvas.isSelected(gain));
   canvas.onMouseDown(560, 205 + kTop, 0, 1);
   canvas.onMouseUp(560, 205 + kTop, 0);
   TEST("Shift-click again removes it", canvas.isSelected(osc) && !canvas.isSelected(gain));

   // Copy / paste through patch JSON.
   canvas.setSelection({ osc, filter });
   const std::string json = canvas.copySelectionJson();
   TEST("Copy writes patch JSON", json.find("\"type\": \"oscillator\"") != std::string::npos &&
                                  json.find("\"type\": \"transport\"") == std::string::npos);
   const int before = canvas.getModuleCount();
   const auto pasted = canvas.pasteJson(json, 300, 500);
   TEST("Paste adds the modules and the cable between them",
        pasted.size() == 2 && canvas.getModuleCount() == before + 2 && canvas.getConnections().size() == 3);
   TEST("Pasted modules are selected", canvas.selection().size() == 2 && canvas.isSelected(pasted[0]));
   canvas.undo();
   TEST("Paste is one undo step", canvas.getModuleCount() == before && canvas.getConnections().size() == 2);
   canvas.redo();
   TEST("Paste redoes", canvas.getModuleCount() == before + 2 && canvas.getConnections().size() == 3);

   // Pasting into another canvas (another tab) works the same way.
   ModuleCanvas other;
   const auto otherIds = other.pasteJson(json, 400, 300);
   TEST("Clipboard JSON pastes into another canvas", otherIds.size() == 2 && other.getConnections().size() == 1);
   TEST("Garbage on the clipboard pastes nothing", other.pasteJson("not json", 0, 0).empty() &&
                                                   other.pasteJson("{\"modules\": 3}", 0, 0).empty());

   canvas.setSelection({ gain });
   const auto duplicated = canvas.duplicateSelection();
   TEST("Duplicate copies the selection beside it",
        duplicated.size() == 1 && canvas.getModule(duplicated[0])->getType() == "gain" &&
        canvas.getModule(duplicated[0])->getX() > canvas.getModule(gain)->getX());

   // Delete the selection: modules and their cables, in one undo step; permanent modules stay.
   const int count = canvas.getModuleCount();
   canvas.setSelection({ osc, filter, canvas.findFirstModuleOfType("transport") });
   canvas.deleteSelection();
   TEST("Delete removes the selection but not Transport",
        canvas.getModuleCount() == count - 2 && canvas.findFirstModuleOfType("transport") >= 0 &&
        canvas.getModule(osc) == nullptr);
   canvas.undo();
   TEST("Delete selection is one undo step", canvas.getModuleCount() == count && canvas.getModule(osc) &&
                                             canvas.getConnections().size() == 3);

   // Delete key works without dragging (the old canvas only deleted mid-drag).
   canvas.setSelection({ duplicated[0] });
   canvas.onKeyDown(46, 0);
   TEST("The Delete key deletes the selection", canvas.getModule(duplicated[0]) == nullptr);

   canvas.selectAll();
   TEST("Select all selects every module", static_cast<int>(canvas.selection().size()) == canvas.getModuleCount());
   canvas.onKeyDown(27, 0);
   TEST("Escape clears the selection", canvas.selection().empty());
}

static void test_canvas_context_menu_and_attributes()
{
   printf("\n=== Canvas context menu and module attributes ===\n");
   ModuleCanvas canvas;
   canvas.setViewTransform(0, 0, 1.0f);
   const int osc = canvas.createModule("oscillator", 100, 200);
   const int gain = canvas.createModule("gain", 400, 200);
   canvas.connectModules(osc, 0, gain, 0);
   canvas.clearUndoHistory();

   canvas.onMouseDown(120, 230 + kTop, 2);
   canvas.onMouseUp(120, 230 + kTop, 2);
   const auto items = canvas.contextMenuItems();
   const auto has = [&](const std::string& label)
   {
      return std::find(items.begin(), items.end(), label) != items.end();
   };
   TEST("Right-click on a module opens its context menu",
        canvas.isContextMenuOpen() && has("Rename") && has("Duplicate") && has("Bypass") && has("Minimize") &&
        has("Delete") && !canvas.isSpawnMenuOpen());

   canvas.runContextMenuItem("Minimize");
   TEST("Minimize collapses the module to its title bar",
        canvas.getModule(osc)->isMinimized() && canvas.getModule(osc)->visualHeight() < 20.0f &&
        !canvas.isContextMenuOpen());
   TEST("A minimized module's cables leave from its title bar",
        canvas.getModule(osc)->portWorldY(0) < canvas.getModule(osc)->getY() + 20.0f);
   canvas.undo();
   TEST("Minimize is undoable", !canvas.getModule(osc)->isMinimized());

   canvas.setModuleEnabled(osc, false);
   TEST("Bypass disables the module", !canvas.getModule(osc)->isEnabled());
   canvas.undo();
   TEST("Bypass is undoable", canvas.getModule(osc)->isEnabled());

   canvas.beginRename(osc);
   TEST("Rename takes the keyboard", canvas.isTextEntryActive() && canvas.isEditingText());
   canvas.onKeyDown(8, 0); // clear "Oscillator"
   for (int i = 0; i < 20; ++i)
      canvas.onKeyDown(8, 0);
   canvas.onTextInput("Lead ");
   canvas.onTextInput("\xC3\xA9"); // é
   canvas.onKeyDown(13, 0);
   TEST("Rename sets the title", canvas.getModule(osc)->getTitle() == "Lead \xC3\xA9" &&
                                 canvas.getModule(osc)->displayName() == "Lead \xC3\xA9" &&
                                 !canvas.isTextEntryActive());
   const std::string saved = serializePatchState(canvas.createStateSnapshot(), 0);
   ModuleCanvas::StateSnapshot reloaded;
   int viewMode = 0;
   std::string error;
   TEST("The title is saved with the patch", deserializePatchState(saved, reloaded, viewMode, error) &&
                                             std::any_of(reloaded.modules.begin(), reloaded.modules.end(),
                                                         [](const auto& m)
                                                         {
                                                            return m.title == "Lead \xC3\xA9";
                                                         }));
   canvas.undo();
   TEST("Rename is undoable", canvas.getModule(osc)->getTitle().empty());

   canvas.beginRename(gain);
   canvas.onTextInput("x");
   canvas.onKeyDown(27, 0);
   TEST("Escape cancels a rename", canvas.getModule(gain)->getTitle().empty() && !canvas.isEditingText());

   const std::string longTitle(200, 'a');
   canvas.setModuleTitle(gain, longTitle);
   TEST("Titles are capped", canvas.getModule(gain)->getTitle().size() == kMaxModuleTitleLength);

   // Comments: a text note that saves with the patch.
   const int note = canvas.createModule("comment", 200, 500);
   TEST("A comment node can be created", note >= 0 && canvas.getModule(note)->getInputs().empty() &&
                                         canvas.getModule(note)->getOutputs().empty());
   canvas.openContextMenu(note, 210, 510 + kTop);
   const auto noteItems = canvas.contextMenuItems();
   TEST("A comment offers Edit text and no Bypass",
        std::find(noteItems.begin(), noteItems.end(), "Edit text") != noteItems.end() &&
        std::find(noteItems.begin(), noteItems.end(), "Bypass") == noteItems.end());
   canvas.runContextMenuItem("Edit text");
   canvas.onTextInput("verse: ");
   canvas.onKeyDown(13, 1); // Shift+Enter: newline
   canvas.onTextInput("filter up");
   canvas.onKeyDown(13, 0);
   std::string text;
   canvas.getModuleStringProperty(note, "text", text);
   TEST("Comment text is edited in place", text == "verse: \nfilter up");
   const float grownHeight = canvas.getModule(note)->getHeight();
   ModuleCanvas copy;
   copy.applyStateSnapshot(canvas.createStateSnapshot());
   std::string copiedText;
   copy.getModuleStringProperty(copy.findFirstModuleOfType("comment"), "text", copiedText);
   TEST("Comments round-trip through the patch", copiedText == text &&
                                                 copy.getModule(copy.findFirstModuleOfType("comment"))->getHeight() ==
                                                 grownHeight);
   canvas.undo();
   canvas.getModuleStringProperty(note, "text", text);
   TEST("Comment edits are undoable", text.empty());

   RecordingRenderer recorder;
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.setModuleEnabled(gain, false);
   canvas.render(recorder, 1280, 720);
   TEST("A bypassed module is marked", drewText(recorder, "BYPASSED"));
   TEST("The status line no longer advertises demo panels", !drewText(recorder, "demo panels"));
}

static void test_canvas_view_and_menus()
{
   printf("\n=== Canvas view, find and spawn menu ===\n");
   ModuleCanvas canvas;
   canvas.setViewTransform(0, 0, 1.0f);

   // Zoom keeps the world point under the pointer fixed, title bar included.
   canvas.setViewTransform(-37, 12, 1.0f);
   const float px = 400.0f, py = 300.0f;
   const float worldX = px / std::as_const(canvas).getScale() - canvas.getOffsetX();
   const float worldY = (py - kTop) / std::as_const(canvas).getScale() - canvas.getOffsetY();
   canvas.zoom(1.5f, px, py);
   const float afterX = (worldX + canvas.getOffsetX()) * std::as_const(canvas).getScale();
   const float afterY = (worldY + canvas.getOffsetY()) * std::as_const(canvas).getScale() + kTop;
   TEST("Zoom anchors on the pointer below the title bar", std::fabs(afterX - px) < 0.01f && std::fabs(afterY - py) < 0.01f);
   canvas.zoom(1e-6f, px, py);
   TEST("Zoom is clamped", std::as_const(canvas).getScale() == ModuleCanvas::kMinScale);
   canvas.zoom(std::nanf(""), px, py);
   TEST("A NaN zoom factor is ignored", std::as_const(canvas).getScale() == ModuleCanvas::kMinScale);

   // Zoom to fit frames every module in the last rendered view.
   const int far = canvas.createModule("gain", 3000, 2000);
   RecordingRenderer recorder;
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   canvas.zoomToFit();
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   TEST("Zoom to fit shows every module", canvas.lastRenderStats().modulesCulled == 0 &&
                                          canvas.lastRenderStats().modulesDrawn == canvas.getModuleCount());
   canvas.resetZoom();
   TEST("Reset zoom returns to 100%", std::as_const(canvas).getScale() == 1.0f);

   // Find: the spawn menu's search over the canvas.
   canvas.setModuleTitle(far, "Far away bus");
   canvas.setViewTransform(0, 0, 1.0f);
   canvas.openFindMenu();
   TEST("Find opens a text field", canvas.isFindMenuOpen() && canvas.isTextEntryActive());
   canvas.onTextInput("far");
   canvas.onKeyDown(13, 0);
   const Module* farModule = canvas.getModule(far);
   const float centreX = (farModule->getX() + farModule->getWidth() * 0.5f + canvas.getOffsetX()) * std::as_const(canvas).getScale();
   TEST("Find centres and selects the module", !canvas.isFindMenuOpen() &&
                                               canvas.selection() == std::vector<int>{ far } &&
                                               std::fabs(centreX - 640.0f) < 2.0f);

   // Spawn menu: the selection can move past the eighth row and stays visible.
   const auto types = spawnMenuTypes(-1, "");
   TEST("The catalogue has more types than the menu has rows", types.size() > 12);
   canvas.openSpawnMenu(100, 100);
   for (int i = 0; i < 11; ++i)
      canvas.onKeyDown(40, 0);
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   TEST("Keyboard selection scrolls the spawn menu", drewText(recorder, types[11].displayName) &&
                                                     !drewText(recorder, types[0].displayName));
   canvas.onKeyDown(38, 0);
   for (int i = 0; i < 12; ++i)
      canvas.onKeyDown(38, 0);
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   TEST("Wrapping to the end shows the last row", drewText(recorder, types.back().displayName));
   for (size_t i = 0; i < types.size() / 8 + 1; ++i)
      canvas.onMouseWheel(0, -500, 120, 200); // eight rows a notch at this delta
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   TEST("The wheel scrolls the spawn menu instead of zooming",
        std::as_const(canvas).getScale() == 1.0f && drewText(recorder, types[0].displayName));
   const int before = canvas.getModuleCount();
   canvas.onTextInput("gain");
   canvas.onKeyDown(13, 0);
   TEST("Enter adds the searched module", canvas.getModuleCount() == before + 1 && !canvas.isSpawnMenuOpen());
}

static void test_filter_labels_do_not_overlap()
{
   printf("\n=== Filter panel layout ===\n");
   ModuleCanvas canvas;
   canvas.setViewTransform(0, 0, 1.0f);
   canvas.createModule("filter", 100, 200);
   RecordingRenderer recorder;
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.render(recorder, 1280, 720);
   float typeY = -1.0f, cvY = -1.0f;
   for (const auto& call : recorder.calls)
   {
      if (call.op == "text" && call.text == "Low-pass")
         typeY = call.y;
      if (call.op == "text" && call.text == "CV")
         cvY = call.y;
   }
   // Baselines a full line apart (the type line is 10 px, port labels 9 px).
   TEST("The Filter's type line sits below its CV port label", typeY > 0.0f && cvY > 0.0f && typeY - cvY >= 10.0f);
}

static void test_descriptor_driven_panels()
{
   printf("\n=== Descriptor-driven panels and learn ranges ===\n");
   ModuleCanvas canvas;
   float minValue = 0.0f, maxValue = 0.0f;
   canvas.controlRangeFor(canvas.findFirstModuleOfType("scale"), "type", minValue, maxValue);
   TEST("MIDI learn reaches every Scale type", minValue == 0.0f && maxValue == 6.0f);
   const int sampler = canvas.createModule("sampler", 100, 200);
   canvas.controlRangeFor(sampler, "mode", minValue, maxValue);
   TEST("MIDI learn reaches every Sampler mode", minValue == 0.0f && maxValue == 2.0f);

   // A knob-only adapter with no UI factory entry gets its panel from the descriptors.
   const int crush = canvas.createModule("bitcrush", 300, 200);
   const auto* panel = dynamic_cast<const SliderPanelModule*>(canvas.getModule(crush));
   TEST("Bitcrush's panel is generated from its param table", panel != nullptr);
   canvas.controlRangeFor(crush, "downsamp", minValue, maxValue);
   TEST("The generated panel reports descriptor ranges", minValue == 1.0f && maxValue == 40.0f);
   canvas.setModuleControlValue(crush, "downsamp", 12.6f);
   float value = 0.0f;
   canvas.getModuleControlValue(crush, "downsamp", value);
   TEST("An Integer display snaps", value == 13.0f);
   RecordingRenderer recorder;
   recorder.beginFrame(1280, 720, 1.0f, 0.0f);
   canvas.setViewTransform(0, 0, 1.0f);
   canvas.render(recorder, 1280, 720);
   TEST("Rows use the descriptor labels", drewText(recorder, "Downsample") && drewText(recorder, "Mix"));

   static constexpr const char* kModes[] = { "One", "Two" };
   static constexpr ParamDescriptor kTable[] = {
      { .id = 0, .name = "level" },
      { .id = 1, .name = "steps", .minValue = 1.0f, .maxValue = 16.0f, .kind = ParamKind::Int },
      { .id = 2, .name = "mode", .maxValue = 1.0f, .kind = ParamKind::Int, .choices = kModes },
      { .id = 3, .name = "secret", .display = ParamDisplay::Hidden },
      { .id = 4, .name = "freq", .minValue = 20.0f, .maxValue = 20000.0f, .label = "Freq", .display = ParamDisplay::Hertz, .logarithmic = true },
   };
   const auto specs = slidersFromParams(kTable);
   TEST("Auto formats follow kind, range and choices",
        specs.size() == 4 && specs[0].format == SliderFormat::Percent && std::string(specs[0].label) == "level" &&
        specs[1].format == SliderFormat::Integer && specs[2].format == SliderFormat::Choice &&
        specs[2].choices.size() == 2 && specs[3].format == SliderFormat::Hertz && specs[3].logarithmic &&
        std::string(specs[3].label) == "Freq");
}

void test_canvas_editor()
{
   test_descriptor_driven_panels();
   test_filter_labels_do_not_overlap();
   test_batched_renderer_headroom();
   test_canvas_z_order_and_cables();
   test_canvas_selection_and_clipboard();
   test_canvas_context_menu_and_attributes();
   test_canvas_view_and_menus();
}
