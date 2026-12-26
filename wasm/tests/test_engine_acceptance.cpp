// Signal engine v2 acceptance (#148).
//
// The feedback-loop demo is the issue's acceptance patch: an LFO sweeps another LFO's rate, each
// note's envelope moves the delay time, and the delay feeds itself back through a filter. It must
// play identically live and offline: through the worklet engine (snapshot codec, 128-frame
// quanta), through the UI module's engine at the block sizes its hosts use, and through
// OfflineRender. Its golden is the demo gallery's record in golden/demos.json (test_golden_demos).
// A 64-node patch built from the same parts must render inside its CPU budget.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include <fstream>
#include <sstream>

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
int bespoke_audio_apply_snapshot(const unsigned char* bytes, int length, int reset);
void bespoke_audio_process(float* left, float* right, int frames, double blockFrame);
}

namespace
{
   constexpr int kRate = 44100;
   constexpr double kSeconds = 3.0;
   constexpr int kFrames = static_cast<int>(kRate * kSeconds);

   bool loadDemo(ModuleCanvas& canvas, const char* path, std::string& error)
   {
      std::ifstream in(path, std::ios::binary);
      if (!in)
      {
         error = std::string("missing ") + path;
         return false;
      }
      std::stringstream text;
      text << in.rdbuf();
      ModuleCanvas::StateSnapshot loaded;
      int viewMode = 0;
      if (!deserializePatchState(text.str(), loaded, viewMode, error))
         return false;
      if (!canvas.applyStateSnapshot(loaded) || canvas.placeholderCount() > 0)
      {
         error = "patch did not apply";
         return false;
      }
      canvas.setTransportPlaying(true);
      return true;
   }

   /** Interleaved stereo from the UI module's engine, driven at one host block size. */
   std::vector<float> renderLive(const AudioGraphSnapshot& graph, int blockSize, int frames)
   {
      AudioGraphEngine engine;
      engine.prepareForBlock(blockSize,
                             std::max(8, graph.processPlan.bufferSlotCount + 4),
                             std::max(4, graph.processPlan.modulationSlotCount + 2));
      engine.prepareRuntimeStates(graph);
      std::vector<float> left(static_cast<size_t>(blockSize)), right(static_cast<size_t>(blockSize));
      float* channels[2] = { left.data(), right.data() };
      std::vector<float> out;
      out.reserve(static_cast<size_t>(frames) * 2u);
      for (int written = 0; written < frames;)
      {
         const int n = std::min(blockSize, frames - written);
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, channels, 2, n, static_cast<float>(kRate));
         gAudioCallbackActive.store(false, std::memory_order_release);
         for (int i = 0; i < n; ++i)
         {
            out.push_back(left[static_cast<size_t>(i)]);
            out.push_back(right[static_cast<size_t>(i)]);
         }
         written += n;
      }
      return out;
   }

   /** Interleaved stereo from the worklet engine: the published snapshot crosses the codec. */
   std::vector<float> renderWorklet(const AudioGraphSnapshot& graph, int frames, std::string& error)
   {
      constexpr int kQuantum = 128;
      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(graph, wire);
      std::vector<float> out;
      if (bespoke_audio_init(kRate, 2048) != 0 ||
          bespoke_audio_apply_snapshot(wire.data(), static_cast<int>(wire.size()), 1) != 0)
      {
         error = "worklet engine refused the snapshot";
         return out;
      }
      std::vector<float> left(kQuantum), right(kQuantum);
      out.reserve(static_cast<size_t>(frames) * 2u);
      for (int written = 0; written < frames; written += kQuantum)
      {
         bespoke_audio_process(left.data(), right.data(), kQuantum, -1.0);
         for (int i = 0; i < kQuantum && written + i < frames; ++i)
         {
            out.push_back(left[static_cast<size_t>(i)]);
            out.push_back(right[static_cast<size_t>(i)]);
         }
      }
      return out;
   }

   float maxDifference(const std::vector<float>& a, const std::vector<float>& b)
   {
      if (a.size() != b.size())
         return INFINITY;
      float worst = 0.0f;
      for (size_t i = 0; i < a.size(); ++i)
         worst = std::max(worst, std::fabs(a[i] - b[i]));
      return worst;
   }

   double rms(const std::vector<float>& signal, size_t begin = 0)
   {
      double sum = 0.0;
      for (size_t i = begin; i < signal.size(); ++i)
         sum += static_cast<double>(signal[i]) * signal[i];
      return signal.size() > begin ? std::sqrt(sum / static_cast<double>(signal.size() - begin)) : 0.0;
   }

   bool allFinite(const std::vector<float>& signal)
   {
      return std::all_of(signal.begin(), signal.end(),
                         [](float v)
                         {
                            return std::isfinite(v);
                         });
   }

   /** Id of the `nth` node of `type`, in module id order (the order the demo lists them). */
   int moduleOfType(const AudioGraphSnapshot& graph, const char* type, int nth = 0)
   {
      const int typeIndex = WasmModuleAdapterRegistry::instance().typeIndexFor(type);
      std::vector<int> ids;
      for (const auto& node : graph.nodes)
      {
         if (node.typeIndex == typeIndex)
            ids.push_back(node.id);
      }
      std::sort(ids.begin(), ids.end());
      return nth < static_cast<int>(ids.size()) ? ids[static_cast<size_t>(nth)] : -1;
   }

   /** The graph without the cables from `source` to `dest`. */
   AudioGraphSnapshot without(const AudioGraphSnapshot& graph, int source, int dest)
   {
      AudioGraphSnapshot copy = graph;
      std::erase_if(copy.connections,
                    [&](const AudioGraphConnection& c)
                    {
                       return c.sourceModuleId == source && c.destModuleId == dest;
                    });
      return copy;
   }

   std::vector<float> offline(const AudioGraphSnapshot& graph, std::string& error)
   {
      std::vector<float> out;
      renderGraphOfflinePcm(graph, kSeconds, kRate, out, error);
      return out;
   }
}

void test_engine_acceptance()
{
   printf("\n=== Signal Engine v2 Acceptance ===\n");
   SampleStore::instance().setDeviceSampleRate(kRate);
   std::string error;

   ModuleCanvas canvas;
   const bool loaded = loadDemo(canvas, "/resource/demos/feedback-loop.json", error);
   if (!loaded)
      printf("  %s\n", error.c_str());
   TEST("The feedback-loop demo loads", loaded);
   if (!loaded)
      return;

   const auto published = canvas.getAudioGraphSnapshot();
   const int slow = moduleOfType(*published, "lfo", 0);
   const int wobble = moduleOfType(*published, "lfo", 1);
   const int env = moduleOfType(*published, "envelope");
   const int delay = moduleOfType(*published, "delay");
   const int loop = moduleOfType(*published, "gain");
   const AudioProcessPlan& plan = published->processPlan;
   TEST("The loop's last cable is its one feedback line",
        plan.valid && plan.feedbackLines.size() == 1 && plan.feedbackLines[0].sourceModuleId == loop &&
        plan.feedbackLines[0].destModuleId == delay);
   int intoWobbleRate = 0, intoDelayTime = 0;
   for (const auto& conn : published->connections)
   {
      intoWobbleRate += conn.sourceModuleId == slow && conn.destModuleId == wobble && isParamPort(conn.destPortIndex);
      intoDelayTime += conn.sourceModuleId == env && conn.destModuleId == delay && isParamPort(conn.destPortIndex);
   }
   TEST("An LFO modulates the other LFO's rate, an envelope the delay time",
        intoWobbleRate == 1 && intoDelayTime == 1 && plan.paramRoutes.size() == 3);

   const std::vector<float> reference = offline(*published, error);
   TEST("Offline render is audible and finite",
        reference.size() == static_cast<size_t>(kFrames) * 2u && allFinite(reference) && rms(reference) > 0.01);

   const std::vector<float> worklet = renderWorklet(*published, kFrames, error);
   const float workletDiff = maxDifference(reference, worklet);
   printf("  worklet (codec, 128-frame quanta) vs offline: max difference %g\n", workletDiff);
   TEST("Worklet engine renders it identically to OfflineRender", workletDiff == 0.0f);

   for (int block : { 128, 512, 1024 })
   {
      const float diff = maxDifference(reference, renderLive(*published, block, kFrames));
      printf("  UI engine at %4d-frame blocks vs offline: max difference %g\n", block, diff);
      TEST(("UI engine at " + std::to_string(block) + "-frame blocks renders it identically").c_str(), diff == 0.0f);
   }

   // Each part is audible: without it the render changes.
   const double tailRms = rms(reference, reference.size() / 2);
   const std::vector<float> noLoop = offline(without(*published, loop, delay), error);
   const std::vector<float> noRateMod = offline(without(*published, slow, wobble), error);
   const std::vector<float> noTimeMod = offline(without(*published, env, delay), error);
   printf("  second-half rms %.4f, without the loop %.4f\n", tailRms, rms(noLoop, noLoop.size() / 2));
   TEST("The feedback loop adds energy", rms(noLoop, noLoop.size() / 2) < tailRms * 0.95);
   TEST("The LFO on the LFO's rate changes the render", maxDifference(reference, noRateMod) > 1e-3f);
   TEST("The envelope on delay time changes the render", maxDifference(reference, noTimeMod) > 1e-3f);

   // A control grid counted from Play: a host block that is not a multiple of 128 still renders
   // the same frames, up to block-rate controls a split piece resamples.
   const float odd = maxDifference(reference, renderLive(*published, 441, kFrames));
   printf("  UI engine at  441-frame blocks vs offline: max difference %g\n", odd);
   TEST("A 441-frame host block stays close to the offline render", odd < 0.05f);
}

void test_engine_acceptance_cpu_budget()
{
   printf("\n=== Signal Engine v2: 64-node CPU budget ===\n");
   ModuleCanvas canvas;
   // Seven copies of the acceptance voice (9 modules each) into one output: 64 audio-graph nodes,
   // with 7 feedback loops, 21 modulation cables (an LFO on an LFO's rate in each) and 7 delays.
   const int out = canvas.createModule("output", 1600, 40);
   for (int v = 0; v < 7; ++v)
   {
      const float y = 40.0f + 300.0f * static_cast<float>(v);
      const int seq = canvas.createModule("notesequencer", 30, y);
      const int osc = canvas.createModule("oscillator", 260, y);
      const int slow = canvas.createModule("lfo", 30, y + 150);
      const int wobble = canvas.createModule("lfo", 260, y + 150);
      const int filter = canvas.createModule("filter", 490, y);
      const int env = canvas.createModule("envelope", 490, y + 150);
      const int delay = canvas.createModule("delay", 720, y);
      const int dark = canvas.createModule("filter", 720, y + 150);
      const int loop = canvas.createModule("gain", 950, y + 150);
      canvas.setModuleControlValue(osc, "waveform", 1.0f);
      canvas.setModuleControlValue(osc, "volume", 0.08f);
      canvas.setModuleControlValue(slow, "rate", 0.2f + 0.05f * static_cast<float>(v));
      canvas.setModuleControlValue(delay, "feedback", 0.0f);
      canvas.setModuleControlValue(loop, "gain", 0.4f);
      canvas.connectModules(seq, 0, osc, 0);
      canvas.connectModules(seq, 0, env, 0);
      canvas.connectModules(osc, 0, filter, 0);
      canvas.connectModules(filter, 0, delay, 0);
      canvas.connectModules(delay, 0, out, 0);
      canvas.connectModules(delay, 0, dark, 0);
      canvas.connectModules(dark, 0, loop, 0);
      canvas.connectModules(loop, 0, delay, 0);
      canvas.connectModulation(slow, 0, wobble, "rate", 0.1f);
      canvas.connectModulation(wobble, 0, filter, "cutoff", 0.05f);
      canvas.connectModulation(env, 0, delay, "time", 0.1f);
   }
   canvas.setTransportPlaying(true);
   const auto graph = canvas.getAudioGraphSnapshot();
   const AudioProcessPlan& plan = graph->processPlan;
   size_t audioNodes = 0;
   for (const auto& node : graph->nodes)
      audioNodes += node.typeIndex != WasmModuleAdapterRegistry::instance().typeIndexFor("transport") &&
                    node.typeIndex != WasmModuleAdapterRegistry::instance().typeIndexFor("scale");
   TEST("The budget patch has 64 nodes, 7 feedback lines and 21 modulation cables",
        plan.valid && audioNodes == 64 && plan.feedbackLines.size() == 7 && plan.paramRoutes.size() == 21);

   constexpr int kBlock = 128;
   AudioGraphEngine engine;
   engine.prepareForBlock(kBlock, std::max(8, plan.bufferSlotCount + 4), std::max(4, plan.modulationSlotCount + 2));
   engine.prepareRuntimeStates(*graph);
   std::vector<float> left(kBlock), right(kBlock);
   float* channels[2] = { left.data(), right.data() };
   const double periodMs = 1000.0 * kBlock / kRate;
   double peak = 0.0;
   // The same blocks with nothing watched, then with every signal tap slot in use.
   const auto measure = [&](double& p50, double& p99)
   {
      std::vector<double> times;
      times.reserve(1000);
      for (int b = 0; b < 1100; ++b)
      {
         const auto start = std::chrono::steady_clock::now();
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(*graph, channels, 2, kBlock, static_cast<float>(kRate));
         gAudioCallbackActive.store(false, std::memory_order_release);
         const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
         if (b >= 100) // the first blocks warm caches and the JIT
            times.push_back(ms);
         for (int i = 0; i < kBlock; ++i)
            peak = std::max(peak, static_cast<double>(std::fabs(left[static_cast<size_t>(i)])));
      }
      std::sort(times.begin(), times.end());
      p50 = times[times.size() / 2];
      p99 = times[times.size() * 99 / 100];
   };
   double p50 = 0.0, p99 = 0.0;
   measure(p50, p99);
   printf("  128-frame block: p50 %.3f ms, p99 %.3f ms (period %.3f ms, p99 %.0f%%)\n", p50, p99, periodMs,
          100.0 * p99 / periodMs);

   std::vector<SignalWatch> watches;
   for (const auto& node : graph->nodes)
   {
      if (watches.size() < static_cast<size_t>(kMaxSignalTaps))
         watches.push_back({ node.id, 0 });
   }
   const int watched = engine.setSignalWatches(watches.data(), static_cast<int>(watches.size()));
   double tappedP50 = 0.0, tappedP99 = 0.0;
   measure(tappedP50, tappedP99);
   engine.setSignalWatches(nullptr, 0);
   printf("  with %d signal taps: p50 %.3f ms, p99 %.3f ms (p50 %+.1f%%)\n", watched, tappedP50, tappedP99,
          100.0 * (tappedP50 - p50) / p50);
   printf(
   "BESPOKE_PERF_JSON {\"bench\":\"engine_64_node_block_tapped\",\"blockFrames\":%d,\"sampleRate\":%d,"
   "\"taps\":%d,\"p50Ms\":%.4f,\"p99Ms\":%.4f,\"untappedP50Ms\":%.4f}\n",
   kBlock, static_cast<int>(kRate), watched, tappedP50, tappedP99, p50);
   TEST("Every signal tap slot can be watched on the 64-node patch", watched == kMaxSignalTaps);
#if !defined(BESPOKE_WASM_INSTRUMENTED_TESTS)
   TEST("64 signal taps keep the 64-node patch under half the block period", tappedP99 < periodMs * 0.5);
#endif
   // One machine-readable line the CI perf job collects into its artifact (scripts/collect_perf.py).
   printf(
   "BESPOKE_PERF_JSON {\"bench\":\"engine_64_node_block\",\"blockFrames\":%d,\"sampleRate\":%d,"
   "\"periodMs\":%.4f,\"p50Ms\":%.4f,\"p99Ms\":%.4f,\"p99PeriodPercent\":%.2f,\"budgetPeriodPercent\":50}\n",
   kBlock, static_cast<int>(kRate), periodMs, p50, p99, 100.0 * p99 / periodMs);
   TEST("The 64-node patch is audible and runs without RT allocations", peak > 0.01 && std::isfinite(peak));
#if defined(BESPOKE_WASM_INSTRUMENTED_TESTS)
   printf("  (timing threshold skipped for the instrumented build)\n");
#else
   TEST("64-node acceptance patch p99 under half the block period", p99 < periodMs * 0.5);
#endif
}
