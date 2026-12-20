// Stem taps for recording (#149): the engine copies armed modules' main outputs into stem buffers
// at the frames each block rendered, stereo, silent when the module does not run; the canvas arms
// only modules with an Audio output, at most kMaxStemArmed, and never saves the flag.
#include "test_common.h"

namespace
{
   constexpr float kRate = 48000.0f;

   struct StemGraph
   {
      AudioGraphSnapshot graph;

      StemGraph()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
      }

      void add(int id, const char* type, const WasmControlMap& controls = {})
      {
         appendAudioGraphNode(graph, id, type, true, controls, {});
      }

      void connect(int src, int dst) { graph.connections.push_back({ src, 0, dst, 0, PortType::Audio, PortType::Audio }); }

      void compile() { compileAudioProcessPlan(graph, graph.processPlan); }
   };

   struct Render
   {
      std::vector<float> outLeft;
      std::vector<float> stems[AudioGraphEngine::kMaxStemTaps][2];
   };

   /** Renders `frames` in host blocks of `block`, collecting the output and every tapped stem. */
   Render render(AudioGraphEngine& engine, const AudioGraphSnapshot& graph, int block, int frames)
   {
      Render result;
      std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
      float* outputs[2] = { l.data(), r.data() };
      for (int written = 0; written < frames; written += block)
      {
         const int n = std::min(block, frames - written);
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, outputs, 2, n, kRate);
         gAudioCallbackActive.store(false, std::memory_order_release);
         result.outLeft.insert(result.outLeft.end(), l.begin(), l.begin() + n);
         for (int stem = 0; stem < engine.stemTapCount(); ++stem)
         {
            for (int ch = 0; ch < 2; ++ch)
            {
               const float* data = engine.stemChannel(stem, ch);
               if (data)
                  result.stems[stem][ch].insert(result.stems[stem][ch].end(), data, data + n);
            }
         }
      }
      return result;
   }

   AudioGraphEngine& prepared(AudioGraphEngine& engine, const AudioGraphSnapshot& graph, int block)
   {
      engine.prepareForBlock(block, graph.processPlan.bufferSlotCount + 4, graph.processPlan.modulationSlotCount + 2);
      engine.resetClock();
      engine.prepareRuntimeStates(graph);
      return engine;
   }

   float maxAbs(const std::vector<float>& audio)
   {
      float peak = 0.0f;
      for (float s : audio)
         peak = std::max(peak, std::fabs(s));
      return peak;
   }

   float maxDifference(const std::vector<float>& a, const std::vector<float>& b, float scale = 1.0f)
   {
      if (a.size() != b.size())
         return 1.0e9f;
      float worst = 0.0f;
      for (size_t i = 0; i < a.size(); ++i)
         worst = std::max(worst, std::fabs(a[i] * scale - b[i]));
      return worst;
   }

   /** osc (1) -> gain 0.5 (2) -> output with no limiter or DC blocker (3). */
   StemGraph oscThroughHalfGain()
   {
      StemGraph g;
      g.add(1, "oscillator", { { "volume", 0.8f }, { "waveform", 0.0f }, { "frequency", 220.0f } });
      g.add(2, "gain", { { "gain", 0.5f } });
      g.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      g.connect(1, 2);
      g.connect(2, 3);
      g.compile();
      return g;
   }

   void testTapsCopyModuleOutputs()
   {
      StemGraph g = oscThroughHalfGain();
      AudioGraphEngine engine;
      prepared(engine, g.graph, 128);
      TEST("No taps by default", engine.stemTapCount() == 0 && engine.stemChannel(0, 0) == nullptr);

      const int ids[] = { 1, 2, 1, -5 };
      TEST("Duplicates and negative ids are dropped", engine.setStemTaps(ids, 4) == 2);
      TEST("Taps keep their order", engine.stemTapModule(0) == 1 && engine.stemTapModule(1) == 2 &&
                                    engine.stemTapModule(2) == -1);

      const Render out = render(engine, g.graph, 128, 2048);
      TEST("Stems cover every rendered frame",
           out.stems[0][0].size() == 2048 && out.stems[1][1].size() == 2048 && out.outLeft.size() == 2048);
      TEST("The oscillator stem carries signal", maxAbs(out.stems[0][0]) > 0.1f);
      TEST("A mono output fills both stem channels", maxDifference(out.stems[0][0], out.stems[0][1]) == 0.0f);
      TEST("The gain stem is the oscillator stem halved", maxDifference(out.stems[0][0], out.stems[1][0], 0.5f) < 1.0e-6f);
      TEST("The gain stem is what reaches the output", maxDifference(out.stems[1][0], out.outLeft) < 1.0e-6f);
   }

   void testBlockSizeAndSplitsDoNotMatter()
   {
      // Timed-note splits and odd host blocks write each piece at its offset: same stem either way.
      StemGraph g = oscThroughHalfGain();
      AudioGraphEngine a;
      AudioGraphEngine b;
      prepared(a, g.graph, 128);
      prepared(b, g.graph, 300);
      const int ids[] = { 2 };
      a.setStemTaps(ids, 1);
      b.setStemTaps(ids, 1);
      const Render ra = render(a, g.graph, 128, 1800);
      const Render rb = render(b, g.graph, 300, 1800);
      TEST("A stem does not depend on the host block size", maxDifference(ra.stems[0][0], rb.stems[0][0]) < 1.0e-6f);
   }

   void testSilenceWhenNotRunning()
   {
      StemGraph g = oscThroughHalfGain();
      AudioGraphEngine engine;
      prepared(engine, g.graph, 128);
      const int ids[] = { 1, 42 };
      TEST("A module missing from the graph can be tapped", engine.setStemTaps(ids, 2) == 2);
      Render out = render(engine, g.graph, 128, 512);
      TEST("A tapped id the graph does not have records silence", maxAbs(out.stems[1][0]) == 0.0f);

      g.graph.transportPlaying = false;
      out = render(engine, g.graph, 128, 512);
      TEST("A stopped transport records silence", maxAbs(out.stems[0][0]) == 0.0f && maxAbs(out.stems[0][1]) == 0.0f);

      g.graph.transportPlaying = true;
      engine.setStemTaps(nullptr, 0);
      TEST("Clearing the taps leaves none", engine.stemTapCount() == 0 && engine.stemChannel(0, 0) == nullptr);
      out = render(engine, g.graph, 128, 256);
      TEST("Without taps the output still renders", maxAbs(out.outLeft) > 0.05f);
   }

   void testTapsAreRealTimeSafe()
   {
      StemGraph g = oscThroughHalfGain();
      AudioGraphEngine engine;
      prepared(engine, g.graph, 128);
      const int ids[] = { 1, 2 };
      engine.setStemTaps(ids, 2); // allocates here, outside the block
      resetAudioRtViolations();
      render(engine, g.graph, 128, 1024);
      const AudioRtViolations rt = audioRtViolations();
      TEST("Stem capture allocates nothing inside processBlock", rt.allocations == 0 && rt.frees == 0);
   }

   void testCanvasArming()
   {
      ModuleCanvas canvas;
      const int osc = canvas.createModule("oscillator", 100, 100);
      const int seq = canvas.createModule("stepsequencer", 300, 100);
      const int out = canvas_module_id(canvas, "output");
      TEST("An oscillator can be armed", canvas.setModuleStemArmed(osc, true));
      TEST("Arming twice changes nothing", !canvas.setModuleStemArmed(osc, true));
      TEST("A note-only module cannot be armed", !canvas.setModuleStemArmed(seq, true));
      TEST("The Output module cannot be armed", out < 0 || !canvas.setModuleStemArmed(out, true));
      TEST("Armed modules are listed", canvas.stemArmedModules() == std::vector<int>{ osc });

      canvas.openContextMenu(osc, 120, 120);
      const auto items = canvas.contextMenuItems();
      TEST("The context menu offers Disarm stem on an armed module",
           std::find(items.begin(), items.end(), "Disarm stem") != items.end());
      TEST("Disarm stem runs from the menu", canvas.runContextMenuItem("Disarm stem") && canvas.stemArmedModules().empty());
      canvas.openContextMenu(osc, 120, 120);
      TEST("Arm stem runs from the menu", canvas.runContextMenuItem("Arm stem") && canvas.stemArmedModules().size() == 1);

      std::vector<int> extra;
      for (int i = 0; i < ModuleCanvas::kMaxStemArmed + 2; ++i)
         extra.push_back(canvas.createModule("oscillator", 100.0f + 50.0f * static_cast<float>(i), 400));
      int armed = 1;
      for (const int id : extra)
         armed += canvas.setModuleStemArmed(id, true) ? 1 : 0;
      TEST("At most kMaxStemArmed modules are armed", armed == ModuleCanvas::kMaxStemArmed &&
                                                      static_cast<int>(canvas.stemArmedModules().size()) == armed);

      const std::string json = serializePatchState(canvas.createStateSnapshot(), 0);
      TEST("Arming is not saved with the patch", json.find("stem") == std::string::npos);
   }
}

void test_stems()
{
   testTapsCopyModuleOutputs();
   testBlockSizeAndSplitsDoNotMatter();
   testSilenceWhenNotRunning();
   testTapsAreRealTimeSafe();
   testCanvasArming();
}
