// Snapshot state off the audio thread's critical path (#148): each module's runtime state is its
// own allocation, stable while other modules come and go, and freed when its module leaves; the
// worklet engine takes long samples in chunks instead of one copy inside a single message.
#include "test_common.h"
#include "BespokeWasm/SampleStore.h"

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
int bespoke_audio_begin_sample(int id, int channels, int frames, int sampleRate, int generation);
int bespoke_audio_append_sample(int id, int generation, const float* data, int count);
void bespoke_audio_evict_sample(int id);
}

namespace
{
   constexpr int kBlock = 128;
   constexpr float kRate = 48000.0f;

   struct Patch
   {
      AudioGraphSnapshot graph;
      AudioGraphEngine engine;

      Patch()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
         engine.prepareForBlock(kBlock, 256, 64);
      }

      void add(int id, const char* type, const WasmControlMap& controls = {}) { appendAudioGraphNode(graph, id, type, true, controls, {}); }

      void connect(int src, int dst) { graph.connections.push_back({ src, 0, dst, 0, PortType::Audio, PortType::Audio }); }

      void remove(int id)
      {
         AudioGraphSnapshot next;
         next.transportPlaying = graph.transportPlaying;
         next.transportBPM = graph.transportBPM;
         for (const AudioGraphNode& node : graph.nodes)
         {
            if (node.id == id)
               continue;
            const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().adapterAt(node.typeIndex);
            appendAudioGraphNode(next, node.id, adapter->typeId(), node.enabled, {}, {});
            const void* params = graph.paramsFor(node);
            if (params && node.paramSize > 0)
               std::memcpy(next.paramsFor(next.nodes.back()), params, node.paramSize);
         }
         for (const AudioGraphConnection& c : graph.connections)
         {
            if (c.sourceModuleId != id && c.destModuleId != id)
               next.connections.push_back(c);
         }
         graph = std::move(next);
      }

      /** Compiles and prepares, as a publish does. */
      void publish()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         engine.prepareRuntimeStates(graph);
      }

      std::vector<float> run(int blocks)
      {
         std::vector<float> out;
         std::vector<float> l(kBlock), r(kBlock);
         float* outputs[2] = { l.data(), r.data() };
         for (int b = 0; b < blocks; ++b)
         {
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(graph, outputs, 2, kBlock, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            out.insert(out.end(), l.begin(), l.end());
         }
         return out;
      }
   };

   void testStableStates()
   {
      Patch patch;
      patch.add(1, "oscillator", { { "frequency", 220.0f }, { "volume", 0.5f } });
      patch.add(2, "delay", { { "time", 0.05f }, { "feedback", 0.0f }, { "mix", 1.0f } });
      patch.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      patch.connect(1, 2);
      patch.connect(2, 3);
      patch.publish();
      const void* oscillator = patch.engine.runtimeStateOf(1);
      const void* delay = patch.engine.runtimeStateOf(2);
      const uint64_t baseBytes = patch.engine.stats().runtimeStateBytes;
      const uint64_t baseStates = patch.engine.stats().runtimeStates; // the output keeps state too
      TEST("Each stateful module holds its own state",
           oscillator && delay && oscillator != delay && baseStates == 3 && baseBytes > 0);

      // The same patch untouched, for comparison.
      Patch reference;
      reference.graph = patch.graph;
      reference.publish();
      std::vector<float> expected = reference.run(4);
      std::vector<float> heard = patch.run(4);

      // Forty modules arrive one publish at a time, between blocks: the playing pair is never moved.
      bool stable = true;
      for (int id = 10; id < 50; ++id)
      {
         patch.add(id, id % 2 ? "reverb" : "filter");
         patch.publish();
         stable = stable && patch.engine.runtimeStateOf(1) == oscillator && patch.engine.runtimeStateOf(2) == delay;
         const auto block = patch.run(1);
         heard.insert(heard.end(), block.begin(), block.end());
         const auto refBlock = reference.run(1);
         expected.insert(expected.end(), refBlock.begin(), refBlock.end());
      }
      TEST("Adding modules never moves a playing module's state", stable);
      float worst = 0.0f;
      for (size_t i = 0; i < heard.size(); ++i)
         worst = std::max(worst, std::fabs(heard[i] - expected[i]));
      TEST("The playing path sounds as if nothing was added", worst == 0.0f && buffer_rms(heard) > 0.05f);

      // Removing them gives their memory back; add / remove cycles do not grow the engine.
      const uint64_t fullBytes = patch.engine.stats().runtimeStateBytes;
      for (int id = 10; id < 50; ++id)
         patch.remove(id);
      patch.publish();
      TEST("Removed modules' state is freed",
           patch.engine.stats().runtimeStateBytes == baseBytes && patch.engine.stats().runtimeStates == baseStates && fullBytes > baseBytes);
      for (int cycle = 0; cycle < 10; ++cycle)
      {
         for (int id = 100; id < 120; ++id)
            patch.add(id, "reverb");
         patch.publish();
         for (int id = 100; id < 120; ++id)
            patch.remove(id);
         patch.publish();
      }
      TEST("Add / remove cycles do not grow the engine", patch.engine.stats().runtimeStateBytes == baseBytes &&
                                                         patch.engine.runtimeStateOf(1) == oscillator);

      // A module that comes back under its id (undo) starts from a fresh state: the delay line is empty.
      Patch echo;
      echo.add(1, "oscillator", { { "frequency", 220.0f }, { "volume", 0.5f } });
      echo.add(2, "delay", { { "time", 0.05f }, { "feedback", 0.0f }, { "mix", 1.0f } });
      echo.add(3, "output", { { "limit", 0.0f }, { "dcblock", 0.0f } });
      echo.connect(1, 2);
      echo.connect(2, 3);
      echo.publish();
      echo.run(40);
      echo.remove(1); // the delay holds 50 ms of oscillator
      echo.remove(2);
      echo.publish();
      echo.add(2, "delay", { { "time", 0.05f }, { "feedback", 0.0f }, { "mix", 1.0f } });
      echo.connect(2, 3);
      echo.publish();
      TEST("A module restored under its id starts from a fresh state", buffer_rms(echo.run(4)) == 0.0f);

      // The same id under another type gets that type's state.
      Patch retyped;
      retyped.add(1, "delay");
      retyped.add(3, "output");
      retyped.connect(1, 3);
      retyped.publish();
      const uint64_t delayBytes = retyped.engine.stats().runtimeStateBytes;
      retyped.remove(1);
      retyped.add(1, "reverb");
      retyped.connect(1, 3);
      retyped.publish();
      const WasmModuleAdapter* reverb = WasmModuleAdapterRegistry::instance().find("reverb");
      const WasmModuleAdapter* output = WasmModuleAdapterRegistry::instance().find("output");
      TEST("An id that changes type gets the new type's state",
           retyped.engine.stats().runtimeStateBytes == reverb->runtimeStateSize() + output->runtimeStateSize() &&
           retyped.engine.stats().runtimeStateBytes != delayBytes);
   }

   void testChunkedSamples()
   {
      bespoke_audio_init(48000, 128);
      SampleStore& store = SampleStore::instance();
      const int id = 4000;
      const int frames = 1000;
      std::vector<float> planar(static_cast<size_t>(frames) * 2);
      for (size_t i = 0; i < planar.size(); ++i)
         planar[i] = static_cast<float>(i) * 0.001f;

      TEST("A transfer starts", bespoke_audio_begin_sample(id, 2, frames, 48000, 7) == 0);
      int remaining = -1;
      bool partialAbsent = true;
      for (size_t offset = 0; offset < planar.size(); offset += 300)
      {
         const int count = static_cast<int>(std::min<size_t>(300, planar.size() - offset));
         remaining = bespoke_audio_append_sample(id, 7, planar.data() + offset, count);
         if (remaining > 0)
            partialAbsent = partialAbsent && !store.findById(id);
      }
      const SampleBuffer* adopted = store.findById(id);
      TEST("A sample is not playable until its last chunk", partialAbsent);
      TEST("The last chunk adopts the sample under its id and generation",
           remaining == 0 && adopted && adopted->channelCount() == 2 && adopted->frameCount() == frames &&
           store.generationOf(id) == 7u);
      TEST("Chunks join in planar order",
           adopted && adopted->channelData(0)[999] == planar[999] && adopted->channelData(1)[0] == planar[1000] &&
           adopted->channelData(1)[999] == planar[1999]);

      TEST("A chunk for a stale generation is refused",
           bespoke_audio_begin_sample(id + 1, 1, 10, 48000, 3) == 0 && bespoke_audio_append_sample(id + 1, 2, planar.data(), 5) == -1);
      TEST("A chunk past the end drops the transfer",
           bespoke_audio_append_sample(id + 1, 3, planar.data(), 11) == -1 &&
           bespoke_audio_append_sample(id + 1, 3, planar.data(), 5) == -1);
      bespoke_audio_begin_sample(id + 2, 1, 10, 48000, 1);
      bespoke_audio_append_sample(id + 2, 1, planar.data(), 5);
      bespoke_audio_evict_sample(id + 2);
      TEST("An eviction stops a transfer", bespoke_audio_append_sample(id + 2, 1, planar.data(), 5) == -1 && !store.findById(id + 2));
      TEST("Bad transfers are refused", bespoke_audio_begin_sample(-1, 1, 10, 48000, 1) == -1 &&
                                        bespoke_audio_begin_sample(id + 3, 3, 10, 48000, 1) == -1 &&
                                        bespoke_audio_begin_sample(id + 3, 1, 0, 48000, 1) == -1);
      bespoke_audio_evict_sample(id);
   }
}

void test_runtime_states()
{
   printf("\n=== Runtime State and Sample Transfer Tests ===\n");
   testStableStates();
   testChunkedSamples();
}
