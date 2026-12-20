// Per-sample parameter ramps and delay time changes (#148): a smoothed audio-rate control glides
// sample by sample instead of stepping once a piece, a delay time jump crossfades between read heads,
// and a cable on delay time moves the head per sample without clicks.
#include "test_common.h"

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr int kBlock = 128;

   /** A tracked graph (generation 1) so the engine keeps live params and smoothers. */
   struct Tracked
   {
      AudioGraphSnapshot graph;
      std::map<int, std::string> types;
      AudioGraphEngine engine;
      std::vector<float> left;
      uint32_t seq = 10;

      Tracked()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
         graph.generation = 1;
         graph.paramSeq = seq;
      }

      void add(int id, const char* type, const WasmControlMap& controls = {})
      {
         appendAudioGraphNode(graph, id, type, true, controls, {});
         types[id] = type;
      }

      void connect(int src, int dst) { graph.connections.push_back({ src, 0, dst, 0, PortType::Audio, PortType::Audio }); }

      void modulate(int src, int dst, const char* control, float depth)
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(types[dst]);
         const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), control) : nullptr;
         AudioGraphConnection c{ src, 0, dst, param ? paramPort(param->id) : 0, PortType::Modulation, PortType::Modulation };
         c.modDepth = depth;
         c.modFlags = kModRouteBipolar;
         graph.connections.push_back(c);
      }

      void prepare()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         engine.prepareForBlock(kBlock, graph.processPlan.bufferSlotCount + 4, graph.processPlan.modulationSlotCount + 2);
         engine.resetClock();
         engine.prepareRuntimeStates(graph);
      }

      bool change(int moduleId, const char* control, float value)
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(types[moduleId]);
         const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), control) : nullptr;
         return param && engine.queueParamChange({ moduleId, param->id, value, ++seq });
      }

      void run(int blocks)
      {
         std::vector<float> l(kBlock), r(kBlock);
         float* outputs[2] = { l.data(), r.data() };
         for (int b = 0; b < blocks; ++b)
         {
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(graph, outputs, 2, kBlock, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            left.insert(left.end(), l.begin(), l.end());
         }
      }
   };

   /** Largest |x[i] - x[i-1]| over [from, to). */
   float maxStep(const std::vector<float>& x, size_t from, size_t to)
   {
      float worst = 0.0f;
      for (size_t i = std::max<size_t>(from, 1); i < std::min(to, x.size()); ++i)
         worst = std::max(worst, std::fabs(x[i] - x[i - 1]));
      return worst;
   }

   void testGainRamp()
   {
      // A 20 Hz square is +1 for 1200 frames: the output is the gain itself, sample by sample.
      Tracked t;
      t.add(1, "oscillator", { { "volume", 1.0f }, { "waveform", 2.0f }, { "frequency", 20.0f } });
      t.add(2, "gain", { { "gain", 1.0f } });
      t.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      t.connect(1, 2);
      t.connect(2, 3);
      t.prepare();
      t.run(1);
      TEST("A gain change is queued", t.change(2, "gain", 0.0f));
      t.run(4); // frames 128..639, all on the square's high half
      bool falling = true;
      bool smallSteps = true;
      for (size_t i = 129; i < 640; ++i)
      {
         falling = falling && t.left[i] < t.left[i - 1];
         smallSteps = smallSteps && t.left[i - 1] - t.left[i] < 0.01f;
      }
      printf("  gain ramp: %.3f at the change, %.3f four blocks later, largest step %.4f\n", t.left[127], t.left[639],
             maxStep(t.left, 128, 640));
      // 512 frames of a 20 ms one-pole: exp(-512 / 960) of the way left.
      const float expected = std::exp(-512.0f / (kRate * kParamSmoothingMs / 1000.0f));
      TEST("A smoothed gain change ramps down every sample, not once a block",
           falling && std::fabs(t.left[639] - expected) < 0.01f);
      TEST("No step of the ramp is larger than a hundredth", smallSteps);
   }

   void testDelayCrossfade()
   {
      // A wet-only delay of a sine: a time jump would land the head on another phase (a click).
      Tracked t;
      t.add(1, "oscillator", { { "volume", 0.5f }, { "waveform", 0.0f }, { "frequency", 220.0f } });
      t.add(2, "delay", { { "time", 0.1f }, { "feedback", 0.0f }, { "mix", 1.0f } });
      t.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      t.connect(1, 2);
      t.connect(2, 3);
      t.prepare();
      t.run(80); // past the first echo
      const size_t changeAt = t.left.size();
      TEST("A delay time change is queued", t.change(2, "time", 0.2037f));
      t.run(40);
      const float steady = maxStep(t.left, changeAt - 2000, changeAt);
      const float across = maxStep(t.left, changeAt, t.left.size());
      printf("  delay time jump: largest step %.4f (steady sine %.4f)\n", across, steady);
      TEST("A delay time jump crossfades without a click", steady > 0.01f && across < steady * 1.25f);

      // A cable on the time moves the head per sample: the echo bends in pitch, never jumps.
      Tracked m;
      m.add(1, "oscillator", { { "volume", 0.5f }, { "waveform", 0.0f }, { "frequency", 220.0f } });
      m.add(2, "delay", { { "time", 0.1f }, { "feedback", 0.0f }, { "mix", 1.0f } });
      m.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      m.add(4, "lfo", { { "rate", 2.0f }, { "depth", 1.0f } });
      m.connect(1, 2);
      m.connect(2, 3);
      m.modulate(4, 2, "time", 0.01f);
      m.prepare();
      const auto routes = m.graph.processPlan.sliceOf(m.graph.processPlan.paramRoutes,
                                                      m.graph.processPlan.paramRoutesOfNode(1));
      TEST("A cable on delay time is audio rate",
           routes.size() == 1 && (routes[0].flags & kPlanRouteAudioRate) != 0);
      m.run(400);
      const float modulatedStep = maxStep(m.left, 6000, m.left.size());
      float diff = 0.0f;
      for (size_t i = 6000; i < std::min(m.left.size(), t.left.size()); ++i)
         diff = std::max(diff, std::fabs(m.left[i] - t.left[i]));
      printf("  delay time on an LFO: largest step %.4f\n", modulatedStep);
      TEST("An LFO on delay time bends the echo smoothly", diff > 0.05f && modulatedStep < steady * 1.3f);
   }
}

void test_param_ramps()
{
   printf("\n=== Parameter Ramp Tests ===\n");
   testGainRamp();
   testDelayCrossfade();
}
