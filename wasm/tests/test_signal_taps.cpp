// Signal taps for the live cables (#158 section 4, built with the cable work): the engine keeps a
// decimated min / max / power history of each watched output, the newest modulation value and the
// last notes, in a fixed bus, without allocating or changing a sample of what the patch plays.
#include "test_common.h"

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr int kBlock = 128;

   /** sequencer -> oscillator -> filter -> gain -> output, with an LFO on the filter cutoff. */
   struct Patch
   {
      ModuleCanvas canvas;
      int seq = -1, osc = -1, filter = -1, gain = -1, out = -1, lfo = -1;

      Patch()
      {
         seq = canvas.createModule("notesequencer", 0, 0);
         osc = canvas.createModule("oscillator", 200, 0);
         filter = canvas.createModule("filter", 400, 0);
         gain = canvas.createModule("gain", 600, 0);
         out = canvas.createModule("output", 800, 0);
         // What the gain plays is then exactly what the host gets.
         canvas.setModuleControlValue(out, "limit", 0.0f);
         canvas.setModuleControlValue(out, "dcblock", 0.0f);
         lfo = canvas.createModule("lfo", 200, 200);
         canvas.setModuleControlValue(lfo, "rate", 8.0f);
         canvas.connectModules(seq, 0, osc, 0);
         canvas.connectModules(osc, 0, filter, 0);
         canvas.connectModules(filter, 0, gain, 0);
         canvas.connectModules(gain, 0, out, 0);
         canvas.connectModulation(lfo, 0, filter, "cutoff", 0.3f);
         canvas.setTransportPlaying(true);
      }
   };

   struct Player
   {
      AudioGraphEngine engine;
      std::shared_ptr<const AudioGraphSnapshot> graph;

      explicit Player(ModuleCanvas& canvas) { adopt(canvas); }

      void adopt(ModuleCanvas& canvas)
      {
         graph = canvas.getAudioGraphSnapshot();
         const AudioProcessPlan& plan = graph->processPlan;
         engine.prepareForBlock(kBlock, std::max(8, plan.bufferSlotCount + 4), std::max(4, plan.modulationSlotCount + 2));
         engine.prepareRuntimeStates(*graph);
      }

      std::vector<float> render(int frames)
      {
         std::vector<float> result;
         std::vector<float> l(kBlock), r(kBlock);
         float* outputs[2] = { l.data(), r.data() };
         for (int written = 0; written < frames; written += kBlock)
         {
            const int n = std::min(kBlock, frames - written);
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(*graph, outputs, 2, n, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            result.insert(result.end(), l.begin(), l.begin() + n);
            result.insert(result.end(), r.begin(), r.begin() + n);
         }
         return result;
      }

      const SignalTap& tap(int slot) const { return engine.signalTapBus()->taps[slot]; }

      /** Renders block by block until `slot` has level (a sequenced note sounds); the last block. */
      std::vector<float> renderUntilHeard(int slot, int maxFrames)
      {
         std::vector<float> last;
         for (int written = 0; written < maxFrames; written += kBlock)
         {
            last = render(kBlock);
            float peak = 0.0f, meanSquare = 0.0f;
            signalTapLevel(tap(slot), 4, peak, meanSquare);
            if (peak > 0.05f)
               break;
         }
         return last;
      }
   };

   SignalTapKind kindOf(const SignalTap& tap)
   {
      return static_cast<SignalTapKind>(tap.kind);
   }

   void testWatchListAndKinds()
   {
      Patch patch;
      Player player(patch.canvas);
      TEST("Nothing is watched by default", player.engine.signalTapBus() == nullptr && player.engine.signalWatchCount() == 0);
      TEST("An empty watch list allocates no bus",
           player.engine.setSignalWatches(nullptr, 0) == 0 && player.engine.signalTapBus() == nullptr);

      const SignalWatch watches[] = { { patch.osc, 0 }, { patch.lfo, 0 }, { patch.seq, 0 }, { patch.osc, 0 }, { -1, 0 }, { 999, 0 }, { patch.gain, 7 } };
      TEST("Duplicates and negative ids are dropped", player.engine.setSignalWatches(watches, 7) == 5);
      const SignalTapBus* bus = player.engine.signalTapBus();
      TEST("Slots follow the watch list", bus && bus->count == 5 && bus->taps[0].moduleId == patch.osc &&
                                          bus->taps[1].moduleId == patch.lfo && bus->taps[2].moduleId == patch.seq);
      TEST("Each slot knows what its output carries",
           kindOf(bus->taps[0]) == SignalTapKind::Audio && kindOf(bus->taps[1]) == SignalTapKind::Modulation &&
           kindOf(bus->taps[2]) == SignalTapKind::Note);
      TEST("A missing module or port has no signal",
           kindOf(bus->taps[3]) == SignalTapKind::None && kindOf(bus->taps[4]) == SignalTapKind::None);

      std::vector<SignalWatch> many;
      for (int i = 0; i < kMaxSignalTaps + 20; ++i)
         many.push_back({ 1000 + i, 0 });
      TEST("The slot count is fixed", player.engine.setSignalWatches(many.data(), static_cast<int>(many.size())) == kMaxSignalTaps);
      TEST("Unwatching frees every slot", player.engine.setSignalWatches(nullptr, 0) == 0 && bus->count == 0 &&
                                          bus->taps[0].moduleId == -1);
   }

   void testAudioModulationAndNotes()
   {
      Patch patch;
      Player player(patch.canvas);
      const SignalWatch watches[] = { { patch.osc, 0 }, { patch.lfo, 0 }, { patch.seq, 0 }, { patch.gain, 0 } };
      player.engine.setSignalWatches(watches, 4);
      player.render(48000);
      const SignalTap& osc = player.tap(0);
      TEST("An audio tap completes a frame every kSignalTapDecimation samples",
           osc.frames == 48000u / kSignalTapDecimation && osc.accCount == 0);
      player.renderUntilHeard(0, 96000);
      float peak = 0.0f, meanSquare = 0.0f;
      signalTapLevel(osc, kSignalTapFrames, peak, meanSquare);
      TEST("The oscillator's tap has level",
           peak > 0.05f && peak <= 1.5f && meanSquare > 0.0f && meanSquare <= peak * peak * 1.0001f);
      bool ordered = true;
      for (int i = 0; i < kSignalTapFrames; ++i)
         ordered = ordered && osc.low[i] <= osc.high[i] && osc.power[i] >= 0.0f;
      TEST("Every frame's low is under its high", ordered);

      const SignalTap& lfo = player.tap(1);
      float lfoLow = 1.0e9f, lfoHigh = -1.0e9f;
      for (int i = 0; i < kSignalTapFrames; ++i)
      {
         lfoLow = std::min(lfoLow, lfo.low[i]);
         lfoHigh = std::max(lfoHigh, lfo.high[i]);
      }
      TEST("A modulation tap follows the LFO", lfo.frames == osc.frames && lfoHigh - lfoLow > 0.2f &&
                                               lfo.value >= lfoLow - 0.2f && lfo.value <= lfoHigh + 0.2f);

      TEST("An LFO's tap carries its phase, an audio tap none",
           lfo.phase >= 0.0f && lfo.phase < 1.0f && osc.phase < 0.0f);
      const float phaseBefore = lfo.phase;
      player.render(kBlock);
      // 8 Hz for 128 frames at 48 kHz is 0.0213 of a cycle.
      const float advanced = std::fmod(lfo.phase - phaseBefore + 1.0f, 1.0f);
      TEST("The phase advances with the LFO", std::fabs(advanced - 8.0f * kBlock / kRate) < 1.0e-3f);

      const SignalTap& seq = player.tap(2);
      const int lastEvent = static_cast<int>((seq.events - 1u) % kSignalTapEvents);
      TEST("A sequencer's tap carries its place in the pattern", seq.phase >= 0.0f && seq.phase < 1.0f);
      TEST("A note tap counts note-ons and keeps the last pitch",
           seq.events >= 2 && seq.eventPitch[lastEvent] > 0 && seq.eventVelocity[lastEvent] > 0 && seq.frames == 0);
   }

   void testNewestFrameMatchesTheOutput()
   {
      // osc (1) -> gain 0.5 (2) -> output with no limiter or DC blocker (3): the gain's tap is what plays.
      AudioGraphSnapshot graph;
      graph.transportPlaying = true;
      graph.transportBPM = 120.0f;
      appendAudioGraphNode(graph, 1, "oscillator", true, { { "volume", 0.8f }, { "waveform", 0.0f }, { "frequency", 220.0f } }, {});
      appendAudioGraphNode(graph, 2, "gain", true, { { "gain", 0.5f } }, {});
      appendAudioGraphNode(graph, 3, "output", true, { { "limit", 0.0f }, { "dcblock", 0.0f } }, {});
      graph.connections.push_back({ 1, 0, 2, 0, PortType::Audio, PortType::Audio });
      graph.connections.push_back({ 2, 0, 3, 0, PortType::Audio, PortType::Audio });
      compileAudioProcessPlan(graph, graph.processPlan);
      AudioGraphEngine engine;
      engine.prepareForBlock(kBlock, graph.processPlan.bufferSlotCount + 4, graph.processPlan.modulationSlotCount + 2);
      engine.resetClock();
      engine.prepareRuntimeStates(graph);
      const SignalWatch watches[] = { { 2, 0 } };
      engine.setSignalWatches(watches, 1);
      std::vector<float> l(kBlock), r(kBlock);
      float* outputs[2] = { l.data(), r.data() };
      for (int block = 0; block < 20; ++block)
      {
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, outputs, 2, kBlock, kRate);
         gAudioCallbackActive.store(false, std::memory_order_release);
      }
      const SignalTap& tap = engine.signalTapBus()->taps[0];
      bool matches = tap.frames == 20u * kBlock / kSignalTapDecimation;
      float peak = 0.0f;
      for (int frame = 0; frame < kBlock / kSignalTapDecimation; ++frame)
      {
         float low = 0.0f, high = 0.0f;
         for (int i = 0; i < kSignalTapDecimation; ++i)
         {
            const size_t at = static_cast<size_t>(frame * kSignalTapDecimation + i);
            const float mid = (l[at] + r[at]) * 0.5f;
            low = i == 0 ? mid : std::min(low, mid);
            high = i == 0 ? mid : std::max(high, mid);
         }
         const int at = signalTapIndex(tap, kBlock / kSignalTapDecimation - 1 - frame);
         matches = matches && std::fabs(tap.low[at] - low) < 1.0e-6f && std::fabs(tap.high[at] - high) < 1.0e-6f;
         peak = std::max(peak, high);
      }
      TEST("The newest frames are the min and max of the newest samples", matches && peak > 0.2f);
      TEST("The newest value is the last sample", std::fabs(tap.value - (l[kBlock - 1] + r[kBlock - 1]) * 0.5f) < 1.0e-6f);
   }

   void testWatchingChangesNoSample()
   {
      Patch plain;
      Patch watched;
      Player a(plain.canvas);
      Player b(watched.canvas);
      std::vector<SignalWatch> watches;
      for (int id : { watched.seq, watched.osc, watched.filter, watched.gain, watched.out, watched.lfo })
         watches.push_back({ id, 0 });
      b.engine.setSignalWatches(watches.data(), static_cast<int>(watches.size()));
      const std::vector<float> ra = a.render(24000);
      const std::vector<float> rb = b.render(24000);
      TEST("A watched patch renders bit-identical audio", ra.size() == rb.size() &&
                                                          std::memcmp(ra.data(), rb.data(), ra.size() * sizeof(float)) == 0);
      float peak = 0.0f;
      for (float s : ra)
         peak = std::max(peak, std::fabs(s));
      TEST("The patch is audible", peak > 0.01f);
   }

   void testSilenceAndStop()
   {
      Patch patch;
      patch.canvas.setModuleControlValue(patch.gain, "gain", 0.0f);
      Player player(patch.canvas);
      const SignalWatch watches[] = { { patch.osc, 0 }, { patch.gain, 0 } };
      player.engine.setSignalWatches(watches, 2);
      player.render(24000);
      player.renderUntilHeard(0, 96000);
      float peak = 0.0f, meanSquare = 0.0f;
      signalTapLevel(player.tap(1), kSignalTapFrames, peak, meanSquare);
      TEST("A muted module's tap is silent", peak < 1.0e-4f && meanSquare < 1.0e-8f);
      signalTapLevel(player.tap(0), kSignalTapFrames, peak, meanSquare);
      TEST("Its source still has level", peak > 0.05f);

      // Narrowing the list keeps the history of what stays.
      const uint32_t frames = player.tap(0).frames;
      const SignalWatch fewer[] = { { patch.gain, 0 }, { patch.osc, 0 } };
      player.engine.setSignalWatches(fewer, 2);
      TEST("A reordered watch keeps its history", player.tap(1).moduleId == patch.osc && player.tap(1).frames == frames);

      // A republished graph (a new cable) keeps the watches.
      patch.canvas.connectModules(patch.osc, 0, patch.out, 0);
      player.adopt(patch.canvas);
      player.render(1024);
      TEST("Watches survive a republish", player.tap(1).frames == frames + 1024u / kSignalTapDecimation);

      patch.canvas.setTransportPlaying(false);
      player.adopt(patch.canvas);
      player.render(1024);
      signalTapLevel(player.tap(1), kSignalTapFrames, peak, meanSquare);
      TEST("A stopped transport clears the taps and writes nothing",
           player.tap(1).frames == 0 && peak == 0.0f && player.tap(1).moduleId == patch.osc);
   }

   void testWriterEdges()
   {
      SignalTap tap;
      resetSignalTap(tap, 3, 0, SignalTapKind::Audio);
      const float nan = std::numeric_limits<float>::quiet_NaN();
      const float left[5] = { 0.5f, nan, -0.25f, 1.0f, 0.0f };
      const float right[5] = { 0.5f, 0.0f, -0.75f, 0.0f, 0.0f };
      writeSignalTap(tap, left, right, 5);
      TEST("A partial frame waits for its samples", tap.frames == 0 && tap.accCount == 5 && tap.value == 0.0f);
      writeSignalTap(tap, left, right, 3);
      TEST("Stereo is read as its mid and NaN as silence",
           tap.frames == 1 && tap.low[0] == -0.5f && tap.high[0] == 0.5f && std::isfinite(tap.power[0]));
      for (int i = 0; i < kSignalTapEvents + 3; ++i)
         writeSignalTapEvent(tap, 60 + i, 2.0f);
      TEST("The event ring wraps and clamps velocity",
           tap.events == static_cast<uint32_t>(kSignalTapEvents + 3) && tap.eventPitch[2] == 60 + kSignalTapEvents + 2 &&
           tap.eventVelocity[2] == 127);
      TEST("The bus copies only its used slots",
           signalTapBusBytes(0) == kSignalTapHeaderBytes &&
           signalTapBusBytes(2) == kSignalTapHeaderBytes + 2 * static_cast<int>(sizeof(SignalTap)) &&
           signalTapBusBytes(1000) == static_cast<int>(sizeof(SignalTapBus)));
   }
}

void test_signal_taps()
{
   printf("\n=== Signal taps ===\n");
   testWatchListAndKinds();
   testAudioModulationAndNotes();
   testNewestFrameMatchesTheOutput();
   testWatchingChangesNoSample();
   testSilenceAndStop();
   testWriterEdges();
}
