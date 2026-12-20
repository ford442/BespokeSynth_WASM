// Latency reporting and compensation (#148): a node that reports latency (the vocoder's one FFT frame)
// makes the plan delay every parallel path that skips it, so the paths meet aligned at any host block
// size. Plan delays, aligned mono and stereo paths, feedback inputs and the codec.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr int kVocoderLatency = 1024;

   struct Graph
   {
      AudioGraphSnapshot graph;

      Graph()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
      }

      void add(int id, const char* type, const WasmControlMap& controls = {}) { appendAudioGraphNode(graph, id, type, true, controls, {}); }

      void connect(int src, int dst, int port = 0) { graph.connections.push_back({ src, 0, dst, port, PortType::Audio, PortType::Audio }); }

      const AudioProcessPlan& compile()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         return graph.processPlan;
      }
   };

   struct Stereo
   {
      std::vector<float> left, right;
   };

   /** Renders `frames` from a fresh engine, in host blocks of `block`. */
   Stereo render(const AudioGraphSnapshot& graph, int block, int frames)
   {
      AudioGraphEngine engine;
      engine.prepareForBlock(block, graph.processPlan.bufferSlotCount + 4, graph.processPlan.modulationSlotCount + 2);
      engine.resetClock();
      engine.prepareRuntimeStates(graph);
      Stereo out;
      std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
      float* outputs[2] = { l.data(), r.data() };
      for (int written = 0; written < frames; written += block)
      {
         const int n = std::min(block, frames - written);
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, outputs, 2, n, kRate);
         gAudioCallbackActive.store(false, std::memory_order_release);
         out.left.insert(out.left.end(), l.begin(), l.begin() + n);
         out.right.insert(out.right.end(), r.begin(), r.begin() + n);
      }
      return out;
   }

   /** Largest |out[i] - gain * reference[i - shift]| (the reference is silent before 0). */
   float shiftedError(const std::vector<float>& out, const std::vector<float>& reference, int shift, float gain)
   {
      float worst = 0.0f;
      for (size_t i = 0; i < out.size(); ++i)
      {
         const long at = static_cast<long>(i) - shift;
         const float expected = at >= 0 && at < static_cast<long>(reference.size()) ? gain * reference[static_cast<size_t>(at)] : 0.0f;
         worst = std::max(worst, std::fabs(out[i] - expected));
      }
      return worst;
   }

   float peak(const std::vector<float>& audio)
   {
      float p = 0.0f;
      for (float s : audio)
         p = std::max(p, std::fabs(s));
      return p;
   }

   const PlanStep* stepFor(const AudioProcessPlan& plan, int moduleId)
   {
      for (const PlanStep& step : plan.steps)
         if (step.moduleId == moduleId)
            return &step;
      return nullptr;
   }

   /** The delay of each audio input of `moduleId`, in cable order. */
   std::vector<int> inputDelays(const AudioProcessPlan& plan, int moduleId)
   {
      std::vector<int> delays;
      if (const PlanStep* step = stepFor(plan, moduleId))
         for (uint32_t i = 0; i < step->audioInputs.count; ++i)
            delays.push_back(plan.audioInputDelays[step->audioInputs.begin + i]);
      return delays;
   }

   const WasmControlMap kSaw = { { "volume", 0.4f }, { "waveform", 1.0f }, { "frequency", 220.0f } };
   const WasmControlMap kPlainOutput = { { "limit", 0.0f }, { "dcblock", 0.0f } };
   const WasmControlMap kDryVocoder = { { "mix", 0.0f } }; // the carrier, one frame late

   /** The oscillator straight into the Output: the reference every other render is compared with. */
   Graph direct()
   {
      Graph g;
      g.add(1, "oscillator", kSaw);
      g.add(4, "output", kPlainOutput);
      g.connect(1, 4);
      g.compile();
      return g;
   }

   /** osc -> vocoder (dry) -> out, and osc -> out without the vocoder. */
   Graph parallelPaths()
   {
      Graph g;
      g.add(1, "oscillator", kSaw);
      g.add(2, "vocoder", kDryVocoder);
      g.add(4, "output", kPlainOutput);
      g.connect(1, 2);
      g.connect(2, 4);
      g.connect(1, 4);
      g.compile();
      return g;
   }

   void testPlanDelays()
   {
      const Graph plain = direct();
      TEST("A graph without latency delays nothing",
           plain.graph.processPlan.compensationFrames == 0 && plain.graph.processPlan.outputLatency == 0 &&
           inputDelays(plain.graph.processPlan, 4) == std::vector<int>{ 0 });

      const Graph parallel = parallelPaths();
      const AudioProcessPlan& plan = parallel.graph.processPlan;
      const PlanStep* vocoder = stepFor(plan, 2);
      TEST("The vocoder step reports one FFT frame", vocoder && vocoder->latency == kVocoderLatency);
      TEST("The path that skips the vocoder waits one frame",
           inputDelays(plan, 4) == (std::vector<int>{ 0, kVocoderLatency }));
      TEST("The plan reports the graph latency and sizes the rings",
           plan.outputLatency == kVocoderLatency && plan.compensationFrames == kVocoderLatency && plan.valid);

      // Two vocoders in series against one: the single path waits one frame, the graph lags two.
      Graph series;
      series.add(1, "oscillator", kSaw);
      series.add(2, "vocoder", kDryVocoder);
      series.add(3, "vocoder", kDryVocoder);
      series.add(5, "vocoder", kDryVocoder);
      series.add(4, "output", kPlainOutput);
      series.connect(1, 2);
      series.connect(2, 3);
      series.connect(3, 4);
      series.connect(1, 5);
      series.connect(5, 4);
      const AudioProcessPlan& seriesPlan = series.compile();
      TEST("Latency adds up along a path and the shorter path waits the difference",
           seriesPlan.outputLatency == 2 * kVocoderLatency &&
           inputDelays(seriesPlan, 4) == (std::vector<int>{ 0, kVocoderLatency }));

      // A feedback cable back into the vocoder is not compensated (its 128-frame delay is the loop's).
      Graph loop;
      loop.add(1, "oscillator", kSaw);
      loop.add(2, "vocoder", kDryVocoder);
      loop.add(3, "gain", { { "gain", 0.25f } });
      loop.add(4, "output", kPlainOutput);
      loop.connect(1, 2);
      loop.connect(2, 3);
      loop.connect(3, 4);
      loop.connect(3, 2);
      const AudioProcessPlan& loopPlan = loop.compile();
      TEST("A feedback input into a latent node is not delayed",
           loopPlan.feedbackLines.size() == 1 && inputDelays(loopPlan, 2) == (std::vector<int>{ 0, 0 }) &&
           loopPlan.compensationFrames == 0 && loopPlan.outputLatency == kVocoderLatency);
   }

   void testVocoderDelaysItsDry()
   {
      const int frames = 6000;
      const Stereo reference = render(direct().graph, 128, frames);
      Graph through;
      through.add(1, "oscillator", kSaw);
      through.add(2, "vocoder", kDryVocoder);
      through.add(4, "output", kPlainOutput);
      through.connect(1, 2);
      through.connect(2, 4);
      through.compile();
      const Stereo out = render(through.graph, 128, frames);
      const float error = shiftedError(out.left, reference.left, kVocoderLatency, 1.0f);
      printf("  vocoder dry against the carrier %d frames late: error %.2e\n", kVocoderLatency, error);
      TEST("The vocoder's dry signal is its carrier exactly one frame late", peak(reference.left) > 0.1f && error < 1.0e-6f);
   }

   void testAlignedPaths()
   {
      const int frames = 6000;
      const Stereo reference = render(direct().graph, 128, frames);
      const Graph parallel = parallelPaths();
      for (int block : { 128, 97, 512, 1024 })
      {
         const Stereo out = render(parallel.graph, block, frames);
         const float error = shiftedError(out.left, reference.left, kVocoderLatency, 2.0f);
         printf("  parallel paths at %4d-frame blocks: error %.2e\n", block, error);
         TEST("Parallel paths around the vocoder meet aligned", error < 1.0e-6f);
      }

      // A stereo path (panned hard right) waits in both channels.
      Graph stereo;
      stereo.add(1, "oscillator", kSaw);
      stereo.add(2, "vocoder", kDryVocoder);
      stereo.add(3, "panner", { { "pan", 1.0f } });
      stereo.add(4, "output", kPlainOutput);
      stereo.connect(1, 2);
      stereo.connect(2, 4);
      stereo.connect(1, 3);
      stereo.connect(3, 4);
      stereo.compile();
      TEST("The panned path waits one frame", inputDelays(stereo.graph.processPlan, 4) == (std::vector<int>{ 0, kVocoderLatency }));
      Graph pannedOnly;
      pannedOnly.add(1, "oscillator", kSaw);
      pannedOnly.add(3, "panner", { { "pan", 1.0f } });
      pannedOnly.add(4, "output", kPlainOutput);
      pannedOnly.connect(1, 3);
      pannedOnly.connect(3, 4);
      pannedOnly.compile();
      const Stereo panned = render(pannedOnly.graph, 128, frames);
      const Stereo both = render(stereo.graph, 97, frames);
      std::vector<float> expectedLeft(panned.left.size()), expectedRight(panned.right.size());
      for (size_t i = 0; i < expectedLeft.size(); ++i)
      {
         expectedLeft[i] = panned.left[i] + reference.left[i];
         expectedRight[i] = panned.right[i] + reference.right[i];
      }
      const float error = std::max(shiftedError(both.left, expectedLeft, kVocoderLatency, 1.0f),
                                   shiftedError(both.right, expectedRight, kVocoderLatency, 1.0f));
      printf("  stereo path beside the vocoder: error %.2e\n", error);
      TEST("A stereo path is delayed in both channels", peak(panned.right) > 0.1f && error < 1.0e-5f);
   }

   void testCodec()
   {
      const Graph parallel = parallelPaths();
      std::vector<uint8_t> bytes;
      encodeAudioGraphSnapshot(parallel.graph, bytes);
      AudioGraphSnapshot decoded;
      std::string error;
      const bool ok = decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error);
      TEST("Latency compensation survives the codec",
           ok && decoded.processPlan.audioInputDelays == parallel.graph.processPlan.audioInputDelays &&
           decoded.processPlan.compensationFrames == kVocoderLatency && decoded.processPlan.outputLatency == kVocoderLatency);

      AudioGraphSnapshot broken = parallel.graph;
      broken.processPlan.audioInputDelays.back() = kMaxLatencyCompensationFrames + 1;
      broken.processPlan.compensationFrames = kMaxLatencyCompensationFrames + 1;
      encodeAudioGraphSnapshot(broken, bytes);
      TEST("A delay past the limit is rejected", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));
      broken = parallel.graph;
      broken.processPlan.compensationFrames = 7;
      encodeAudioGraphSnapshot(broken, bytes);
      TEST("Ring sizes that do not add up are rejected", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));
      broken = parallel.graph;
      broken.processPlan.outputLatency = -1;
      encodeAudioGraphSnapshot(broken, bytes);
      TEST("A negative graph latency is rejected", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));
   }
}

void test_latency()
{
   printf("\n=== Latency Compensation Tests ===\n");
   testPlanDelays();
   testVocoderDelaysItsDry();
   testAlignedPaths();
   testCodec();
}
