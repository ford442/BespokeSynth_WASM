// Per-parameter modulation (#148): cables onto controls, modulators modulating modulators, audio-rate
// controls, audio outputs as modulation, the depth fast path, and the codec / patch JSON / undo round trips.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"

namespace
{
   constexpr float kRate = 44100.0f;
   constexpr int kBlock = 512;

   /** A raw snapshot driven like the live engine (untracked, so the snapshot is read every block). */
   struct Graph
   {
      AudioGraphSnapshot graph;
      AudioGraphEngine engine;
      std::map<int, std::string> types;
      std::vector<float> left = std::vector<float>(kBlock);
      std::vector<float> right = std::vector<float>(kBlock);
      std::vector<float> all;

      Graph()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
      }

      void add(int id, const char* type, const WasmControlMap& controls = {})
      {
         appendAudioGraphNode(graph, id, type, true, controls, {});
         types[id] = type;
      }

      void connect(int src, int srcPort, int dst, int dstPort, PortType type, PortType destType)
      {
         graph.connections.push_back({ src, srcPort, dst, dstPort, type, destType });
      }

      void connect(int src, int dst) { connect(src, 0, dst, 0, PortType::Audio, PortType::Audio); }

      /** A cable onto a control, as ModuleCanvas publishes it. */
      void modulate(int src, int dst, const char* control, float depth, bool bipolar = true,
                    PortType sourceType = PortType::Modulation)
      {
         const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find(types[dst]);
         const ParamDescriptor* param = adapter ? findParam(adapter->paramTable(), control) : nullptr;
         AudioGraphConnection c{ src, 0, dst, param ? paramPort(param->id) : 0, sourceType, PortType::Modulation };
         c.modDepth = depth;
         c.modFlags = bipolar ? kModRouteBipolar : kModRouteNoFlags;
         graph.connections.push_back(c);
      }

      bool prepare()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         engine.prepareForBlock(kBlock, 128, 32);
         engine.prepareRuntimeStates(graph);
         return graph.processPlan.valid;
      }

      void run(int blocks)
      {
         for (int b = 0; b < blocks; ++b)
         {
            float* outputs[2] = { left.data(), right.data() };
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(graph, outputs, 2, kBlock, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            all.insert(all.end(), left.begin(), left.end());
         }
      }

      int nodeIndex(int moduleId) const { return graph.processPlan.nodeIndexByModuleId[static_cast<size_t>(moduleId)]; }

      int stepIndex(int moduleId) const
      {
         const auto& steps = graph.processPlan.steps;
         for (size_t i = 0; i < steps.size(); ++i)
         {
            if (steps[i].moduleId == moduleId)
               return static_cast<int>(i);
         }
         return -1;
      }

      const PlanStep* step(int moduleId) const
      {
         const int i = stepIndex(moduleId);
         return i >= 0 ? &graph.processPlan.steps[static_cast<size_t>(i)] : nullptr;
      }

      std::span<const PlanParamRoute> routesInto(int moduleId) const
      {
         const PlanRange range = graph.processPlan.paramRoutesOfNode(nodeIndex(moduleId));
         return graph.processPlan.sliceOf(graph.processPlan.paramRoutes, range);
      }
   };

   /** Peak of each `window`-frame run: the amplitude envelope of a carrier well above 1 / window. */
   std::vector<float> envelope(const std::vector<float>& signal, size_t window, size_t begin = 0, size_t end = 0)
   {
      end = end == 0 ? signal.size() : std::min(end, signal.size());
      std::vector<float> out;
      for (size_t start = begin; start + window <= end; start += window)
      {
         float peak = 0.0f;
         for (size_t i = start; i < start + window; ++i)
            peak = std::max(peak, std::fabs(signal[i]));
         out.push_back(peak);
      }
      return out;
   }

   /** Upward crossings of the midpoint between the envelope's extremes (with 10% hysteresis). */
   int envelopeCycles(const std::vector<float>& env)
   {
      if (env.empty())
         return 0;
      const auto [lo, hi] = std::minmax_element(env.begin(), env.end());
      const float mid = (*lo + *hi) * 0.5f;
      const float band = (*hi - *lo) * 0.1f;
      if (*hi - *lo < 1e-4f)
         return 0;
      int cycles = 0;
      bool below = env.front() < mid;
      for (float v : env)
      {
         if (below && v > mid + band)
         {
            ++cycles;
            below = false;
         }
         else if (!below && v < mid - band)
            below = true;
      }
      return cycles;
   }

   float peakOf(const std::vector<float>& signal)
   {
      float peak = 0.0f;
      for (float v : signal)
         peak = std::max(peak, std::fabs(v));
      return peak;
   }

   /** carrier oscillator (1) -> gain (2) -> output (3), limiter and DC blocker off. */
   void carrierChain(Graph& g, float carrierHz, float gain)
   {
      g.add(1, "oscillator", { { "frequency", carrierHz }, { "volume", 0.5f }, { "waveform", 0.0f } });
      g.add(2, "gain", { { "gain", gain } });
      g.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      g.connect(1, 2);
      g.connect(2, 3);
   }

   /** The B-LFO's cycles over ~4 s of a gain tremolo, with an optional A-LFO on B's rate. */
   int tremoloCycles(Graph& g, bool modulateRate)
   {
      carrierChain(g, 2000.0f, 0.5f);
      // B before A in node order: the plan must still run A first.
      g.add(4, "lfo", { { "rate", 1.0f }, { "depth", 1.0f }, { "shape", 0.0f } });
      g.add(5, "lfo", { { "rate", 5.0f }, { "depth", 1.0f }, { "shape", 0.0f } });
      g.modulate(4, 2, "gain", 0.5f);
      if (modulateRate)
         g.modulate(5, 4, "rate", 0.1f, false); // B's rate 1 .. ~3 Hz, ~2 Hz on average
      g.prepare();
      g.run(345); // ~4 s
      return envelopeCycles(envelope(g.all, 441));
   }

   struct LiveRig
   {
      ModuleCanvas canvas;
      AudioGraphEngine engine;
      std::vector<float> all;

      LiveRig()
      {
         engine.prepareForBlock(kBlock, 128, 32);
         canvas.setSnapshotListener([this](const AudioGraphSnapshot& graph)
                                    {
                                       engine.prepareRuntimeStates(graph);
                                    });
         canvas.setParamSink([this](const ParamChange& change)
                             {
                                return engine.queueParamChange(change);
                             });
      }

      void render(int blocks)
      {
         const auto graph = canvas.getAudioGraphSnapshot();
         std::vector<float> left(kBlock), right(kBlock);
         float* outputs[2] = { left.data(), right.data() };
         for (int b = 0; b < blocks; ++b)
         {
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(*graph, outputs, 2, kBlock, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            all.insert(all.end(), left.begin(), left.end());
         }
      }
   };

   struct FilterPatch
   {
      int osc = -1;
      int filter = -1;
      int cutoffLfo = -1;
      int resonanceLfo = -1;
   };

   /** saw -> filter -> output, one LFO on the cutoff and one on the resonance (in that order). */
   FilterPatch buildFilterPatch(ModuleCanvas& canvas, float cutoffDepth, float resonanceDepth)
   {
      FilterPatch p;
      p.osc = canvas.createModule("oscillator", 0, 0);
      p.filter = canvas.createModule("filter", 200, 0);
      const int out = canvas.createModule("output", 400, 0);
      p.cutoffLfo = canvas.createModule("lfo", 0, 200);
      p.resonanceLfo = canvas.createModule("lfo", 200, 200);
      canvas.setModuleControlValue(p.osc, "frequency", 110.0f);
      canvas.setModuleControlValue(p.osc, "waveform", 1.0f);
      canvas.setModuleControlValue(p.resonanceLfo, "rate", 3.0f);
      canvas.setModuleControlValue(out, "limit", 0.0f);
      canvas.connectModules(p.osc, 0, p.filter, 0);
      canvas.connectModules(p.filter, 0, out, 0);
      canvas.connectModulation(p.cutoffLfo, 0, p.filter, "cutoff", cutoffDepth);
      canvas.connectModulation(p.resonanceLfo, 0, p.filter, "resonance", resonanceDepth);
      canvas.setTransportPlaying(true);
      return p;
   }

   std::vector<float> renderSnapshot(const AudioGraphSnapshot& graph, int blocks)
   {
      AudioGraphEngine engine;
      engine.prepareForBlock(kBlock, 128, 32);
      engine.prepareRuntimeStates(graph);
      std::vector<float> left(kBlock), right(kBlock), all;
      float* outputs[2] = { left.data(), right.data() };
      for (int b = 0; b < blocks; ++b)
      {
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, outputs, 2, kBlock, kRate);
         gAudioCallbackActive.store(false, std::memory_order_release);
         all.insert(all.end(), left.begin(), left.end());
      }
      return all;
   }

   void testParamMath()
   {
      constexpr ParamDescriptor linear{ .id = 0, .name = "x", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 1.0f, .offset = 0 };
      constexpr ParamDescriptor logHz{ .id = 0, .name = "f", .minValue = 20.0f, .maxValue = 20000.0f, .defaultValue = 1000.0f, .offset = 0, .logarithmic = true };
      TEST("Linear modulation adds depth x range", std::fabs(modulateParamValue(linear, 1.0f, 0.25f) - 1.5f) < 1e-5f);
      TEST("Modulation clamps to the control's range",
           modulateParamValue(linear, 1.0f, 0.9f) == 2.0f && modulateParamValue(linear, 1.0f, -0.9f) == 0.0f);
      // A tenth of 20..20000 Hz (three decades) is a third of a decade up: x 10^0.3.
      TEST("Logarithmic modulation moves in octaves",
           std::fabs(modulateParamValue(logHz, 1000.0f, 0.1f) - 1995.26f) < 0.5f &&
           std::fabs(modulateParamValue(logHz, 1000.0f, -0.1f) - 501.19f) < 0.5f);
      TEST("A non-finite amount leaves the control alone", modulateParamValue(linear, 1.0f, NAN) == 1.0f);
      TEST("Param ports sit past every input port",
           isParamPort(paramPort(0)) && paramIdOfPort(paramPort(7)) == 7 && !isParamPort(3));
   }

   void testModulatorChain()
   {
      Graph plainGraph;
      const int plain = tremoloCycles(plainGraph, false);
      Graph chainGraph;
      const int chained = tremoloCycles(chainGraph, true);
      const Graph* g = &chainGraph;
      const PlanStep* a = g->step(5);
      const PlanStep* b = g->step(4);
      TEST("Modulators are plan steps", a && b && a->kind == PlanStepKind::Modulation && b->kind == PlanStepKind::Modulation);
      TEST("A modulator runs before the modulator it modulates",
           g->stepIndex(5) >= 0 && g->stepIndex(5) < g->stepIndex(4) && g->stepIndex(4) < g->stepIndex(2));
      const auto routes = g->routesInto(4);
      TEST("The rate cable reads the first LFO's modulation slot",
           routes.size() == 1 && a && routes[0].source.slot == a->outBufferSlot && !routes[0].source.audio &&
           (routes[0].flags & kPlanRouteAudioRate) == 0);
      TEST("An unmodulated LFO tremolo runs at its rate", plain >= 3 && plain <= 5);
      printf("  tremolo cycles: %d plain, %d with the rate modulated\n", plain, chained);
      TEST("An LFO on another LFO's rate speeds it up", chained >= 7 && chained <= 9);
      TEST("No node was skipped", g->engine.stats().skippedNodes == 0);
   }

   void testAudioRateControl()
   {
      Graph g;
      carrierChain(g, 2000.0f, 0.5f);
      g.add(4, "lfo", { { "rate", 20.0f }, { "depth", 1.0f } });
      g.modulate(4, 2, "gain", 0.5f);
      g.prepare();
      const auto routes = g.routesInto(2);
      TEST("A cable on an audio-rate control is flagged audio rate",
           routes.size() == 1 && (routes[0].flags & kPlanRouteAudioRate) != 0);
      g.run(40);
      // A 20 Hz tremolo moves a lot within one 512-frame block: the gain follows per sample.
      float largestStep = 0.0f;
      for (size_t block = 4; block < 40; ++block)
      {
         const size_t start = block * kBlock;
         const float head = peakOf(std::vector<float>(g.all.begin() + static_cast<long>(start),
                                                      g.all.begin() + static_cast<long>(start + 64)));
         const float tail = peakOf(std::vector<float>(g.all.begin() + static_cast<long>(start + kBlock - 64),
                                                      g.all.begin() + static_cast<long>(start + kBlock)));
         largestStep = std::max(largestStep, std::fabs(head - tail));
      }
      TEST("An audio-rate control changes within a block", largestStep > 0.08f);

      // Block rate (no kParamAudioRate): the LFO's own depth control.
      Graph h;
      carrierChain(h, 2000.0f, 0.5f);
      h.add(4, "lfo", { { "rate", 1.0f }, { "depth", 0.5f } });
      h.add(5, "lfo", { { "rate", 2.0f } });
      h.modulate(5, 4, "depth", 0.5f);
      h.prepare();
      const auto depthRoutes = h.routesInto(4);
      TEST("A cable on another control runs at block rate",
           depthRoutes.size() == 1 && (depthRoutes[0].flags & kPlanRouteAudioRate) == 0);
   }

   void testPolarity()
   {
      auto silentShare = [](bool bipolar)
      {
         Graph g;
         carrierChain(g, 2000.0f, 0.0f);
         g.add(4, "lfo", { { "rate", 2.0f }, { "depth", 1.0f } });
         g.modulate(4, 2, "gain", 1.0f, bipolar);
         g.prepare();
         g.run(87);
         const auto env = envelope(g.all, 441);
         int silent = 0;
         for (float v : env)
            silent += v < 0.005f ? 1 : 0;
         return static_cast<float>(silent) / static_cast<float>(std::max<size_t>(1, env.size()));
      };
      const float bipolar = silentShare(true);
      const float unipolar = silentShare(false);
      printf("  silent share: bipolar %.2f, unipolar %.2f\n", bipolar, unipolar);
      TEST("A bipolar cable from a knob at 0 is silent half the time", bipolar > 0.4f && bipolar < 0.6f);
      TEST("A unipolar cable maps a bipolar LFO to 0..1", unipolar < 0.12f);

      ModuleCanvas canvas;
      const int env = canvas.createModule("envelope", 0, 0);
      const int lfo = canvas.createModule("lfo", 0, 100);
      const int gain = canvas.createModule("gain", 200, 0);
      canvas.connectModulation(env, 0, gain, "gain");
      canvas.connectModulation(lfo, 0, gain, "gain");
      const auto mods = canvas.modulationsOf(gain, "gain");
      TEST("A cable takes its source's polarity (envelope unipolar, LFO bipolar)",
           mods.size() == 2 && !mods[0].bipolar && mods[1].bipolar && mods[0].depth == kDefaultModDepth);
   }

   void testAudioSources()
   {
      // A 20 Hz oscillator on the gain control: audio drives a control.
      Graph g;
      carrierChain(g, 4000.0f, 0.5f);
      g.add(4, "oscillator", { { "frequency", 20.0f }, { "volume", 1.0f } });
      g.modulate(4, 2, "gain", 0.5f, true, PortType::Audio);
      g.prepare();
      const auto routes = g.routesInto(2);
      const PlanStep* source = g.step(4);
      TEST("An audio output can drive a control",
           routes.size() == 1 && source && routes[0].source.audio && routes[0].source.slot == source->outBufferSlot);
      g.run(87);
      const int cycles = envelopeCycles(envelope(g.all, 110));
      printf("  audio-rate tremolo cycles in 1 s: %d\n", cycles);
      TEST("The control follows the audio signal", cycles >= 18 && cycles <= 22);

      // The same oscillator into the gain's Mod port (an Audio cable into a Modulation input).
      Graph h;
      carrierChain(h, 4000.0f, 0.0f);
      h.add(4, "oscillator", { { "frequency", 20.0f }, { "volume", 1.0f } });
      h.connect(4, 0, 2, 1, PortType::Audio, PortType::Modulation);
      h.prepare();
      const PlanStep* gainStep = h.step(2);
      const auto inputs = gainStep ? h.graph.processPlan.modulationInputsOf(*gainStep) : std::span<const PlanSignal>{};
      TEST("An audio output can feed a Modulation port", inputs.size() == 1 && inputs[0].audio);
      h.run(20);
      TEST("The Mod port opens the VCA from audio", peakOf(h.all) > 0.1f);
   }

   void testHeldRoutes()
   {
      Graph g;
      g.add(1, "stepsequencer", { { "pitch", 60.0f } });
      g.add(2, "lfo", { { "rate", 1.0f } });
      g.add(3, "output", {});
      g.modulate(2, 1, "pitch", 0.1f);
      g.prepare();
      const auto routes = g.routesInto(1);
      const PlanStep* lfo = g.step(2);
      const auto held = lfo ? g.graph.processPlan.heldRoutesOf(*lfo) : std::span<const int>{};
      TEST("A cable into an event emitter reads a held value",
           routes.size() == 1 && (routes[0].flags & kPlanRouteHeld) != 0 && held.size() == 1 &&
           g.graph.processPlan.paramRoutes[static_cast<size_t>(held[0])].destNodeIndex == g.nodeIndex(1));
      g.run(8);
      TEST("An emitter with a modulated control runs", g.engine.stats().skippedNodes == 0);
   }

   void testCanvasRules()
   {
      ModuleCanvas canvas;
      const int seq = canvas.createModule("stepsequencer", 0, 0);
      const int lfo = canvas.createModule("lfo", 0, 100);
      const int gain = canvas.createModule("gain", 200, 0);
      const int osc = canvas.createModule("oscillator", 200, 100);
      TEST("A Note output cannot modulate a control", !canvas.connectModulation(seq, 0, gain, "gain"));
      TEST("An unknown control cannot be modulated", !canvas.connectModulation(lfo, 0, gain, "nope"));
      TEST("A module cannot modulate itself", !canvas.connectModulation(lfo, 0, lfo, "rate"));
      TEST("An LFO and an oscillator can modulate a control",
           canvas.connectModulation(lfo, 0, gain, "gain", 0.5f) && canvas.connectModulation(osc, 0, gain, "gain", -0.2f));
      TEST("A duplicate modulation cable is refused", !canvas.connectModulation(lfo, 0, gain, "gain"));
      TEST("Depth is clamped to -1..1",
           canvas.setModulationDepth(lfo, 0, gain, "gain", 3.0f) && canvas.modulationsOf(gain, "gain")[0].depth == 1.0f);
      TEST("A depth change on a missing cable fails", !canvas.setModulationDepth(seq, 0, gain, "gain", 0.5f));
   }

   void testDepthFastPath()
   {
      LiveRig rig;
      const int osc = rig.canvas.createModule("oscillator", 0, 0);
      const int gain = rig.canvas.createModule("gain", 200, 0);
      const int out = rig.canvas.createModule("output", 400, 0);
      const int lfo = rig.canvas.createModule("lfo", 0, 200);
      rig.canvas.setModuleControlValue(osc, "frequency", 2000.0f);
      rig.canvas.setModuleControlValue(gain, "gain", 0.5f);
      rig.canvas.setModuleControlValue(out, "limit", 0.0f);
      rig.canvas.setModuleControlValue(lfo, "rate", 4.0f);
      rig.canvas.connectModules(osc, 0, gain, 0);
      rig.canvas.connectModules(gain, 0, out, 0);
      rig.canvas.connectModulation(lfo, 0, gain, "gain", 0.0f);
      rig.canvas.setTransportPlaying(true);
      rig.render(44);
      const auto still = envelope(rig.all, 441, 4096);

      const uint64_t compiles = audioPlanCompileCount();
      const auto before = rig.canvas.stats();
      rig.canvas.setModulationDepth(lfo, 0, gain, "gain", 0.5f, false);
      const auto after = rig.canvas.stats();
      const size_t mark = rig.all.size();
      rig.render(44);
      const auto moving = envelope(rig.all, 441, mark + 4096);
      const auto [stillLo, stillHi] = std::minmax_element(still.begin(), still.end());
      const auto [moveLo, moveHi] = std::minmax_element(moving.begin(), moving.end());
      TEST("A depth change compiles no plan and publishes nothing",
           audioPlanCompileCount() == compiles && after.publishCount == before.publishCount &&
           after.paramChangesSent == before.paramChangesSent + 1);
      TEST("Depth 0 leaves the control still", *stillHi - *stillLo < 0.01f);
      TEST("The new depth is what plays", *moveHi - *moveLo > 0.2f);

      // The second cable of a module: a fast-path depth sounds exactly like one compiled in.
      LiveRig live;
      const FilterPatch p = buildFilterPatch(live.canvas, 0.3f, 0.25f);
      const uint64_t publishes = live.canvas.stats().publishCount;
      live.canvas.setModulationDepth(p.resonanceLfo, 0, p.filter, "resonance", -0.6f, false);
      live.render(30);
      LiveRig compiled;
      buildFilterPatch(compiled.canvas, 0.3f, -0.6f);
      compiled.render(30);
      LiveRig unchanged;
      buildFilterPatch(unchanged.canvas, 0.3f, 0.25f);
      unchanged.render(30);
      TEST("A fast-path depth reaches the right cable",
           live.canvas.stats().publishCount == publishes && live.all == compiled.all && live.all != unchanged.all &&
           peakOf(live.all) > 0.01f);

      // What the worklet engine is sent carries the live depth.
      const AudioGraphSnapshot snapshot = live.canvas.liveAudioGraphSnapshot();
      const auto& routes = snapshot.processPlan.paramRoutes;
      TEST("The live snapshot carries fast-path depths", routes.size() == 2 && routes[1].depth == -0.6f);
   }

   void testCodecRoundTrip()
   {
      LiveRig rig;
      buildFilterPatch(rig.canvas, 0.3f, 0.25f);
      // What the worklet is sent: the publish plus fast-path changes (transport play among them).
      const auto published = std::make_shared<const AudioGraphSnapshot>(rig.canvas.liveAudioGraphSnapshot());
      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(*published, wire);
      AudioGraphSnapshot decoded;
      std::string error;
      const bool ok = decodeAudioGraphSnapshot(wire.data(), wire.size(), decoded, error);
      if (!ok)
         printf("  decode error: %s\n", error.c_str());
      TEST("A snapshot with modulation cables decodes",
           ok && decoded.processPlan.paramRoutes.size() == 2 &&
           decoded.processPlan.paramRoutesByNode.size() == published->processPlan.paramRoutesByNode.size());
      const auto local = renderSnapshot(*published, 20);
      const auto remote = renderSnapshot(decoded, 20);
      TEST("Modulation renders identically after the round trip", local == remote && peakOf(local) > 0.01f);

      AudioGraphSnapshot broken = *published;
      broken.processPlan.paramRoutes[0].destNodeIndex = 99;
      std::vector<uint8_t> brokenWire;
      encodeAudioGraphSnapshot(broken, brokenWire);
      AudioGraphSnapshot ignored;
      const bool rejectedNode = !decodeAudioGraphSnapshot(brokenWire.data(), brokenWire.size(), ignored, error);
      broken = *published;
      broken.processPlan.paramRoutes[0].source.slot = 999;
      encodeAudioGraphSnapshot(broken, brokenWire);
      const bool rejectedSlot = !decodeAudioGraphSnapshot(brokenWire.data(), brokenWire.size(), ignored, error);
      broken = *published;
      broken.processPlan.paramRoutes[0].depth = NAN;
      encodeAudioGraphSnapshot(broken, brokenWire);
      const bool rejectedDepth = !decodeAudioGraphSnapshot(brokenWire.data(), brokenWire.size(), ignored, error);
      TEST("Malformed modulation routes are rejected", rejectedNode && rejectedSlot && rejectedDepth);
   }

   void testPatchJson()
   {
      ModuleCanvas canvas;
      const int lfo = canvas.createModule("lfo", 0, 0);
      const int env = canvas.createModule("envelope", 0, 100);
      const int filter = canvas.createModule("filter", 200, 0);
      canvas.connectModulation(lfo, 0, filter, "cutoff", 0.4f);
      canvas.connectModulation(env, 0, filter, "resonance", -0.3f);
      canvas.setModulationBipolar(lfo, 0, filter, "cutoff", false);
      const std::string json = serializePatchState(canvas.createStateSnapshot(), 0);
      TEST("Patch JSON names the modulated control", json.find("\"param\"") != std::string::npos &&
                                                     json.find("\"cutoff\"") != std::string::npos &&
                                                     json.find("\"depth\"") != std::string::npos);

      ModuleCanvas::StateSnapshot state;
      int viewMode = 0;
      std::string error;
      const bool parsed = deserializePatchState(json, state, viewMode, error);
      ModuleCanvas loaded;
      const bool applied = parsed && loaded.applyStateSnapshot(state);
      const auto cutoff = loaded.modulationsOf(filter, "cutoff");
      const auto resonance = loaded.modulationsOf(filter, "resonance");
      TEST("Modulation cables survive save and load",
           applied && cutoff.size() == 1 && cutoff[0].sourceId == lfo && std::fabs(cutoff[0].depth - 0.4f) < 1e-6f &&
           !cutoff[0].bipolar && resonance.size() == 1 && std::fabs(resonance[0].depth + 0.3f) < 1e-6f &&
           !resonance[0].bipolar);
   }

   void testUndo()
   {
      ModuleCanvas canvas;
      const int lfo = canvas.createModule("lfo", 0, 0);
      const int gain = canvas.createModule("gain", 200, 0);
      canvas.clearUndoHistory();
      auto depth = [&]()
      {
         const auto mods = canvas.modulationsOf(gain, "gain");
         return mods.empty() ? -9.0f : mods[0].depth;
      };

      canvas.connectModulation(lfo, 0, gain, "gain");
      TEST("Connecting a modulation cable is one undo step", canvas.undoDepth() == 1);
      canvas.undo();
      const bool removed = canvas.modulationsOf(gain, "gain").empty();
      canvas.redo();
      TEST("Undo / redo remove and restore a modulation cable", removed && depth() == kDefaultModDepth);

      canvas.setModulationDepth(lfo, 0, gain, "gain", 0.5f);
      canvas.setModulationDepth(lfo, 0, gain, "gain", 0.7f);
      TEST("A depth drag coalesces into one undo step", canvas.undoDepth() == 2 && depth() == 0.7f);
      canvas.undo();
      const float undone = depth();
      canvas.redo();
      TEST("Undo / redo of a depth change", undone == kDefaultModDepth && depth() == 0.7f);

      canvas.setModulationBipolar(lfo, 0, gain, "gain", false);
      canvas.undo();
      const bool bipolarAgain = canvas.modulationsOf(gain, "gain")[0].bipolar;
      TEST("Undo of a polarity change", bipolarAgain && depth() == 0.7f);

      canvas.deleteModule(lfo);
      const bool gone = canvas.modulationsOf(gain, "gain").empty();
      canvas.undo();
      TEST("Undo of a delete restores its modulation cables at their depth", gone && depth() == 0.7f);
   }
}

void test_modulation()
{
   printf("\n=== Per-parameter modulation Tests ===\n");
   testParamMath();
   testModulatorChain();
   testAudioRateControl();
   testPolarity();
   testAudioSources();
   testHeldRoutes();
   testCanvasRules();
   testDepthFastPath();
   testCodecRoundTrip();
   testPatchJson();
   testUndo();
}
