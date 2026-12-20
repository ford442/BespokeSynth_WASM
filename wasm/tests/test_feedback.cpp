// Feedback cables (#148): a cable that closes a loop is delayed by exactly kFeedbackDelayFrames instead
// of silencing the patch. Plan shape, the exact delay at any host block size, loops of modulators,
// a filtered audio loop, ring lifetime across republishes, the codec and the canvas marking.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/Theme.h"
#include "RecordingRenderer.h"

namespace
{
   constexpr float kRate = 48000.0f;

   struct Loop
   {
      AudioGraphSnapshot graph;
      std::map<int, std::string> types;

      Loop()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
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

      const AudioProcessPlan& compile()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         return graph.processPlan;
      }
   };

   /** Renders `frames` of the left channel from a fresh engine, in host blocks of `block`. */
   std::vector<float> render(const AudioGraphSnapshot& graph, int block, int frames)
   {
      AudioGraphEngine engine;
      engine.prepareForBlock(block, graph.processPlan.bufferSlotCount + 4, graph.processPlan.modulationSlotCount + 2);
      engine.resetClock();
      engine.prepareRuntimeStates(graph);
      std::vector<float> left;
      std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
      float* outputs[2] = { l.data(), r.data() };
      for (int written = 0; written < frames; written += block)
      {
         const int n = std::min(block, frames - written);
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, outputs, 2, n, kRate);
         gAudioCallbackActive.store(false, std::memory_order_release);
         left.insert(left.end(), l.begin(), l.begin() + n);
      }
      return left;
   }

   float maxDifference(const std::vector<float>& a, const std::vector<float>& b)
   {
      if (a.size() != b.size())
         return 1.0e9f;
      float worst = 0.0f;
      for (size_t i = 0; i < a.size(); ++i)
         worst = std::max(worst, std::fabs(a[i] - b[i]));
      return worst;
   }

   bool finiteAndBounded(const std::vector<float>& audio, float bound)
   {
      return std::all_of(audio.begin(), audio.end(), [bound](float s)
                         {
                            return std::isfinite(s) && std::fabs(s) <= bound;
                         });
   }

   /** A slow square (constant for 1200 frames) through a 0.5 gain to an Output with no limiter or DC blocker. */
   Loop squareThroughHalfGain()
   {
      Loop loop;
      loop.add(1, "oscillator", { { "volume", 1.0f }, { "waveform", 2.0f }, { "frequency", 20.0f } });
      loop.add(2, "gain", { { "gain", 0.5f } });
      loop.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      loop.connect(1, 2);
      loop.connect(2, 3);
      return loop;
   }

   void testPlanShape()
   {
      // osc -> A -> B -> out, then B -> A closes the loop: that last cable is the feedback line.
      Loop loop;
      loop.add(1, "oscillator", { { "volume", 0.5f } });
      loop.add(2, "filter", { { "cutoff", 900.0f } });
      loop.add(3, "gain", { { "gain", 0.5f } });
      loop.add(4, "output");
      loop.connect(1, 2);
      loop.connect(2, 3);
      loop.connect(3, 4);
      loop.connect(3, 2);
      const AudioProcessPlan& plan = loop.compile();
      TEST("A loop compiles to a valid plan", plan.valid && !plan.hasCycle);
      TEST("The cable that closed the loop is the one feedback line",
           plan.feedbackLines.size() == 1 && plan.feedbackLines[0].sourceModuleId == 3 &&
           plan.feedbackLines[0].destModuleId == 2 && plan.feedbackLines[0].delayed.audio == 1);
      int filterStep = -1, gainStep = -1;
      for (size_t i = 0; i < plan.steps.size(); ++i)
      {
         filterStep = plan.steps[i].moduleId == 2 ? static_cast<int>(i) : filterStep;
         gainStep = plan.steps[i].moduleId == 3 ? static_cast<int>(i) : gainStep;
      }
      bool readsDelayed = false;
      bool delayedIsOwnSlot = plan.feedbackLines.size() == 1;
      if (filterStep >= 0 && plan.feedbackLines.size() == 1)
      {
         for (int slot : plan.audioInputSlotsOf(plan.steps[static_cast<size_t>(filterStep)]))
            readsDelayed = readsDelayed || slot == plan.feedbackLines[0].delayed.slot;
         for (const PlanStep& step : plan.steps)
         {
            delayedIsOwnSlot = delayedIsOwnSlot && step.outBufferSlot != plan.feedbackLines[0].delayed.slot;
            for (int aux : plan.slice(plan.auxOutputSlots, step.auxOutputs))
               delayedIsOwnSlot = delayedIsOwnSlot && aux != plan.feedbackLines[0].delayed.slot;
         }
      }
      TEST("The filter still runs before the gain and reads the delayed slot",
           filterStep >= 0 && filterStep < gainStep && readsDelayed);
      TEST("The delayed signal has a slot no step writes", delayedIsOwnSlot);
      TEST("The gain step writes the line after it runs",
           gainStep >= 0 && plan.steps[static_cast<size_t>(gainStep)].feedbackWrites.count == 1 &&
           plan.feedbackLines[0].source.slot == plan.steps[static_cast<size_t>(gainStep)].outBufferSlot);

      // The same cables in another order: B -> A first, so A -> B closes the loop.
      Loop reordered;
      reordered.add(1, "oscillator", { { "volume", 0.5f } });
      reordered.add(2, "filter", { { "cutoff", 900.0f } });
      reordered.add(3, "gain", { { "gain", 0.5f } });
      reordered.add(4, "output");
      reordered.connect(3, 2);
      reordered.connect(1, 2);
      reordered.connect(2, 3);
      reordered.connect(3, 4);
      const AudioProcessPlan& other = reordered.compile();
      TEST("Connection order decides which cable of a loop is delayed",
           other.valid && other.feedbackLines.size() == 1 && other.feedbackLines[0].sourceModuleId == 2 &&
           other.feedbackLines[0].destModuleId == 3);

      Loop self = squareThroughHalfGain();
      self.connect(2, 2);
      const AudioProcessPlan& selfPlan = self.compile();
      TEST("A module cabled into itself is a feedback line",
           selfPlan.valid && selfPlan.feedbackLines.size() == 1 && selfPlan.feedbackLines[0].sourceModuleId == 2 &&
           selfPlan.feedbackLines[0].destModuleId == 2);
   }

   void testExactDelay()
   {
      // y[n] = 0.5 * (x[n] + y[n - 128]): the plain render gives 0.5 * x, the loop adds itself back.
      Loop plain = squareThroughHalfGain();
      plain.compile();
      Loop looped = squareThroughHalfGain();
      looped.connect(2, 2);
      looped.compile();
      const int frames = 4800;
      const std::vector<float> direct = render(plain.graph, 128, frames);
      std::vector<float> expected(direct.size());
      for (size_t n = 0; n < direct.size(); ++n)
         expected[n] = direct[n] + (n >= kFeedbackDelayFrames ? 0.5f * expected[n - kFeedbackDelayFrames] : 0.0f);
      bool exact = buffer_rms(direct) > 0.1f;
      for (int block : { 128, 512, 97, 1024, 64 })
      {
         const float error = maxDifference(render(looped.graph, block, frames), expected);
         printf("  feedback echo, %d-frame blocks: max error %.2e\n", block, error);
         exact = exact && error < 1.0e-5f;
      }
      TEST("A feedback cable delays exactly 128 frames at blocks of 128, 512, 97, 1024 and 64", exact);
      TEST("The echo has not started before frame 128",
           std::fabs(expected[127] - direct[127]) < 1.0e-6f && std::fabs(expected[128] - direct[128]) > 0.1f);
   }

   void testModulatorLoop()
   {
      // Two LFOs on each other's rate, one of them a tremolo on a tone.
      Loop loop;
      loop.add(1, "lfo", { { "rate", 3.0f }, { "depth", 1.0f } });
      loop.add(2, "lfo", { { "rate", 5.0f }, { "depth", 1.0f } });
      loop.add(3, "oscillator", { { "volume", 0.5f }, { "frequency", 330.0f } });
      loop.add(4, "gain", { { "gain", 0.5f } });
      loop.add(5, "output", { { "limit", 0.0f } });
      loop.modulate(1, 2, "rate", 0.3f);
      loop.modulate(2, 1, "rate", 0.3f);
      loop.connect(3, 4);
      loop.modulate(2, 4, "gain", 0.5f);
      loop.connect(4, 5);
      const AudioProcessPlan& plan = loop.compile();
      TEST("Two modulators on each other's rate compile with one modulation feedback line",
           plan.valid && plan.feedbackLines.size() == 1 && plan.feedbackLines[0].delayed.audio == 0 &&
           plan.feedbackLines[0].sourceModuleId == 2 && plan.feedbackLines[0].destModuleId == 1);
      const std::vector<float> a = render(loop.graph, 128, 48000);
      const std::vector<float> b = render(loop.graph, 512, 48000);
      TEST("The modulator loop plays (it used to silence the patch)", buffer_rms(a) > 0.02f && finiteAndBounded(a, 2.0f));
      TEST("The modulator loop renders the same at 128- and 512-frame blocks", maxDifference(a, b) < 1.0e-5f);
   }

   void testFilteredLoop()
   {
      // A resonant filter whose output is fed back through a gain: the classic filtered feedback loop.
      Loop loop;
      loop.add(1, "noise", { { "volume", 0.3f } });
      loop.add(2, "filter", { { "cutoff", 700.0f }, { "resonance", 0.1f } });
      loop.add(3, "gain", { { "gain", 0.5f } });
      loop.add(4, "output", { { "limit", 0.0f } });
      loop.connect(1, 2);
      loop.connect(2, 3);
      loop.connect(3, 4);
      loop.connect(3, 2);
      const AudioProcessPlan& plan = loop.compile();
      const std::vector<float> a = render(loop.graph, 128, 48000);
      const std::vector<float> b = render(loop.graph, 1024, 48000);
      Loop open = loop;
      open.graph.connections.pop_back();
      open.compile();
      const std::vector<float> dry = render(open.graph, 128, 48000);
      printf("  filtered loop rms %.3f (open %.3f), 128 vs 1024 blocks max diff %.2e\n", buffer_rms(a), buffer_rms(dry),
             maxDifference(a, b));
      TEST("A filtered feedback loop compiles", plan.valid && plan.feedbackLines.size() == 1);
      // Loop gain under 1 (Q ~1.2, gain 0.5): the loop rings on the input but settles, never clips.
      const std::vector<float> second(a.begin() + 12000, a.begin() + 24000);
      const std::vector<float> last(a.end() - 12000, a.end());
      TEST("The filtered loop is stable and louder than the open chain",
           finiteAndBounded(a, 0.5f) && buffer_rms(a) > buffer_rms(dry) * 1.1f &&
           buffer_rms(last) < buffer_rms(second) * 1.5f);
      TEST("The filtered loop renders the same at 128- and 1024-frame blocks", maxDifference(a, b) < 1.0e-5f);
   }

   void testRingLifetime()
   {
      Loop looped = squareThroughHalfGain();
      looped.connect(2, 2);
      looped.compile();
      // A copy of the snapshot (as a republish that keeps the loop would be) continues the echo.
      AudioGraphSnapshot copy = looped.graph;
      AudioGraphEngine engine;
      engine.prepareForBlock(128, 16, 4);
      engine.resetClock();
      engine.prepareRuntimeStates(looped.graph);
      std::vector<float> l(128), r(128), out;
      float* outputs[2] = { l.data(), r.data() };
      for (int b = 0; b < 20; ++b)
      {
         engine.processBlock(b < 10 ? looped.graph : copy, outputs, 2, 128, kRate);
         out.insert(out.end(), l.begin(), l.end());
      }
      TEST("A republish with the same loops keeps the echo going",
           maxDifference(out, render(looped.graph, 128, 20 * 128)) < 1.0e-6f);

      // Stop and play again: the loop starts from silence, not from the tail it was stopped on.
      AudioGraphSnapshot stopped = looped.graph;
      stopped.transportPlaying = false;
      engine.processBlock(stopped, outputs, 2, 128, kRate);
      engine.processBlock(looped.graph, outputs, 2, 128, kRate);
      Loop plain = squareThroughHalfGain();
      plain.compile();
      AudioGraphEngine plainEngine;
      plainEngine.prepareForBlock(128, 16, 4);
      plainEngine.resetClock();
      plainEngine.prepareRuntimeStates(plain.graph);
      std::vector<float> pl(128), pr(128);
      float* plainOutputs[2] = { pl.data(), pr.data() };
      for (int b = 0; b < 21; ++b)
         plainEngine.processBlock(plain.graph, plainOutputs, 2, 128, kRate); // the oscillator at the same phase
      bool silentRing = true;
      for (int i = 0; i < 128; ++i)
         silentRing = silentRing && std::fabs(l[static_cast<size_t>(i)] - pl[static_cast<size_t>(i)]) < 1.0e-6f;
      TEST("Play after stop starts the loop from silence", silentRing);
   }

   void testCodec()
   {
      Loop looped = squareThroughHalfGain();
      looped.connect(2, 2);
      looped.compile();
      std::vector<uint8_t> bytes;
      encodeAudioGraphSnapshot(looped.graph, bytes);
      AudioGraphSnapshot decoded;
      std::string error;
      const bool ok = decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error);
      TEST("A plan with a feedback line survives the codec",
           ok && decoded.processPlan.feedbackLines.size() == 1 && decoded.processPlan.feedbackLineIndices.size() == 1);
      TEST("The decoded loop renders identically",
           ok && maxDifference(render(decoded, 128, 2048), render(looped.graph, 128, 2048)) == 0.0f);

      AudioGraphSnapshot broken = looped.graph;
      broken.processPlan.feedbackLineIndices[0] = 7;
      encodeAudioGraphSnapshot(broken, bytes);
      TEST("A feedback index past the lines is rejected", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));
      broken = looped.graph;
      broken.processPlan.feedbackLines[0].delayed.slot = broken.processPlan.bufferSlotCount;
      encodeAudioGraphSnapshot(broken, bytes);
      TEST("A delayed slot outside the plan is rejected", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));
   }

   void testCanvas()
   {
      ModuleCanvas canvas;
      const int osc = canvas.createModule("oscillator", 40, 80);
      const int filter = canvas.createModule("filter", 240, 80);
      const int gain = canvas.createModule("gain", 440, 80);
      const int out = canvas.createModule("output", 640, 80);
      canvas.connectModules(osc, 0, filter, 0);
      canvas.connectModules(filter, 0, gain, 0);
      canvas.connectModules(gain, 0, out, 0);
      RecordingRenderer open;
      canvas.render(open, 1280, 720);
      const bool closed = canvas.connectModules(gain, 0, filter, 0);
      int feedbackCables = 0;
      bool loopCableMarked = false;
      for (const Connection& conn : canvas.getConnections())
      {
         feedbackCables += conn.feedback ? 1 : 0;
         loopCableMarked = loopCableMarked || (conn.feedback && conn.sourceModuleId == gain && conn.destModuleId == filter);
      }
      TEST("The canvas accepts a cable that closes a loop", closed);
      TEST("Only the loop-closing cable is marked feedback", feedbackCables == 1 && loopCableMarked);
      const auto snapshot = canvas.getAudioGraphSnapshot();
      TEST("The published graph plays the loop",
           snapshot && snapshot->processPlan.valid && snapshot->processPlan.feedbackLines.size() == 1);

      RecordingRenderer looped;
      canvas.render(looped, 1280, 720);
      bool amberBead = false;
      for (const auto& call : looped.calls)
      {
         amberBead = amberBead || (call.op == "fill" && call.color.r == UITheme::kAccentAmber.r &&
                                   call.color.g == UITheme::kAccentAmber.g && call.color.b == UITheme::kAccentAmber.b);
      }
      TEST("A feedback cable is drawn dashed, with an amber bead",
           amberBead && looped.count("circle") == open.count("circle") + 1);

      canvas.disconnectModules(gain, filter);
      bool anyMarked = false;
      for (const Connection& conn : canvas.getConnections())
         anyMarked = anyMarked || conn.feedback;
      TEST("Removing the loop cable clears the marking", !anyMarked);
   }
}

void test_feedback()
{
   printf("\n=== Feedback Cable Tests ===\n");
   testPlanShape();
   testExactDelay();
   testModulatorLoop();
   testFilteredLoop();
   testRingLifetime();
   testCodec();
   testCanvas();
}
