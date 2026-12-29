// Voices start, stop, retrigger and get stolen without clicks, and releases last as long as they should.
//
// A click is a jump the waveform itself never makes. For every note-driven module the largest step
// between two samples is measured while a single note sounds; a phrase of notes may not exceed what
// that many voices could add up to.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/VoiceAllocator.h"
#include "BespokeWasm/adapters/DrumSynthModuleAdapter.h"
#include "BespokeWasm/adapters/EnvelopeModuleAdapter.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include "BespokeWasm/dsp/SampleReader.h"
#include "BespokeWasm/dsp/StealTail.h"
#include <string>

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr float kTau = 6.28318530718f;

   int ms(float milliseconds)
   {
      return static_cast<int>(milliseconds * 0.001f * kRate);
   }

   struct TimedEvent
   {
      int frame;
      WasmNoteEvent note;
   };

   TimedEvent on(int frame, int pitch, float velocity = 1.0f)
   {
      return { frame, { pitch, velocity, true } };
   }
   TimedEvent off(int frame, int pitch)
   {
      return { frame, { pitch, 0.0f, false } };
   }

   using Stereo = std::vector<float>[2];

   /** One module played directly, in blocks that split at every event as the engine's do. */
   struct Voice
   {
      const WasmModuleAdapter* adapter = nullptr;
      std::vector<uint64_t> params;
      std::vector<uint64_t> state;
      float downstreamReleaseMs = 0.0f;
      uint32_t noteSourceKey = 0;
      Stereo out;

      Voice(const char* type, const WasmControlMap& controls, const SampleBuffer* sample = nullptr)
      : adapter(WasmModuleAdapterRegistry::instance().find(type))
      , params(adapter->paramsSize() / 8 + 1)
      , state(adapter->runtimeStateSize() / 8 + 1)
      {
         adapter->initParams(params.data());
         adapter->fillParams(controls, params.data());
         if (sample && std::string(type) == "sampler")
            reinterpret_cast<SamplerParams*>(params.data())->sample = sample;
         adapter->initRuntimeState(state.data());
      }
      Voice(const Voice&) = delete;
      Voice& operator=(const Voice&) = delete;
      ~Voice() { adapter->destroyRuntimeState(state.data()); }

      template <typename State>
      const State& stateAs() const
      {
         return *reinterpret_cast<const State*>(state.data());
      }

      /** Appends `frames` of `events` (their frames counted from here, in order) to `out`. */
      void play(const std::vector<TimedEvent>& events, int frames)
      {
         size_t next = 0;
         for (int at = 0; at < frames;)
         {
            std::vector<WasmNoteEvent> now;
            while (next < events.size() && events[next].frame <= at)
               now.push_back(events[next++].note);
            int count = std::min(128, frames - at);
            if (next < events.size())
               count = std::min(count, events[next].frame - at);
            WasmAudioProcessContext context;
            context.sampleRate = kRate;
            context.numSamples = count;
            context.hasNoteCable = true;
            context.noteSourceKey = noteSourceKey;
            context.downstreamReleaseMs = downstreamReleaseMs;
            context.notes = now.empty() ? nullptr : now.data();
            context.noteCount = static_cast<int>(now.size());
            context.numChannels = adapter->outputChannelCount(params.data(), context);
            float left[128] = {};
            float right[128] = {};
            float* channels[2] = { left, context.numChannels == 2 ? right : nullptr };
            adapter->processAudio(state.data(), params.data(), channels, context);
            out[0].insert(out[0].end(), left, left + count);
            out[1].insert(out[1].end(), channels[1] ? right : left, (channels[1] ? right : left) + count);
            at += count;
         }
      }
   };

   float largestStep(const std::vector<float>& audio, size_t from = 0, size_t to = SIZE_MAX)
   {
      float largest = 0.0f;
      for (size_t i = std::max<size_t>(1, from); i < std::min(to, audio.size()); ++i)
         largest = std::max(largest, std::fabs(audio[i] - audio[i - 1]));
      return largest;
   }

   float peakOf(const std::vector<float>& audio, int from, int to)
   {
      float peak = 0.0f;
      for (int i = std::max(0, from); i < std::min(to, static_cast<int>(audio.size())); ++i)
         peak = std::max(peak, std::fabs(audio[static_cast<size_t>(i)]));
      return peak;
   }

   float rmsOf(const std::vector<float>& audio, int from, int to)
   {
      double sum = 0.0;
      for (int i = from; i < to; ++i)
         sum += static_cast<double>(audio[static_cast<size_t>(i)]) * audio[static_cast<size_t>(i)];
      return static_cast<float>(std::sqrt(sum / std::max(1, to - from)));
   }

   std::vector<float> sineSample(float hz, int frames, float level = 0.8f)
   {
      std::vector<float> pcm(static_cast<size_t>(frames));
      for (int i = 0; i < frames; ++i)
         pcm[static_cast<size_t>(i)] = level * std::sin(kTau * hz * static_cast<float>(i) / kRate);
      return pcm;
   }

   /** 220 Hz with a level of 0.8: any cut inside it is a step of up to 0.8, its own steps are 0.023. */
   const SampleBuffer& toneSample()
   {
      static const SampleBuffer sample(sineSample(220.0f, ms(4000.0f)), 1, static_cast<int>(kRate), "click-tone", "tone.wav");
      return sample;
   }

   // --- Clicks, module by module ---

   struct Player
   {
      const char* label;
      const char* type;
      WasmControlMap controls;
      bool drum = false; // notes are pads: no pitches, no stealing
   };

   std::vector<Player> players()
   {
      return {
         { "oscillator sine", "oscillator", { { "volume", 0.8f } } },
         { "oscillator triangle", "oscillator", { { "volume", 0.8f }, { "waveform", 3.0f } } },
         { "oscillator sine, 7 unison", "oscillator", { { "volume", 0.8f }, { "unison", 7.0f }, { "spread", 1.0f } } },
         { "sampler one-shot", "sampler", { { "volume", 1.0f }, { "mode", 0.0f }, { "start", 0.13f }, { "end", 0.37f } } },
         { "sampler loop", "sampler", { { "volume", 1.0f }, { "mode", 1.0f }, { "start", 0.13f } } },
         { "sampler gate", "sampler", { { "volume", 1.0f }, { "mode", 2.0f }, { "start", 0.13f } } },
         { "fmsynth", "fmsynth", { { "mod", 1.0f } } },
         { "singleoscillator", "singleoscillator", { { "osc", 0.0f }, { "vol", 1.0f } } },
         { "karplusstrong", "karplusstrong", {} },
         { "seaofgrain", "seaofgrain", {} },
         { "drumsynth kick", "drumsynth", { { "vol0", 1.0f }, { "noise0", 0.0f } }, true },
      };
   }

   /**
    * Plays `events` and compares the largest step with the steps of the same notes one at a time,
    * times the voices that can sound together.
    */
   bool playsClean(const Player& player, const char* what, const std::vector<TimedEvent>& events, int frames, int voices)
   {
      float natural = 0.0f;
      for (const TimedEvent& event : events)
      {
         if (!event.note.isNoteOn)
            continue;
         Voice alone(player.type, player.controls, &toneSample());
         alone.play({ on(0, event.note.pitch, event.note.velocity) }, ms(120.0f));
         natural = std::max({ natural, largestStep(alone.out[0]), largestStep(alone.out[1]) });
      }
      Voice voice(player.type, player.controls, &toneSample());
      voice.play(events, frames);
      const float step = std::max(largestStep(voice.out[0]), largestStep(voice.out[1]));
      // A fade adds its own slope: at most 1/96 of the level a sample (2 ms), and releases about as much.
      const float limit = static_cast<float>(voices) * natural * 1.1f + 0.012f;
      const bool silentInput = peakOf(voice.out[0], 0, frames) < 0.01f;
      if (step > limit || silentInput)
         printf("  %s, %s: step %.4f, limit %.4f, peak %.3f\n", player.label, what, step, limit, peakOf(voice.out[0], 0, frames));
      return step <= limit && !silentInput;
   }

   void testClicks()
   {
      // The sampled modules play the tone too: seaofgrain reads it from the SampleStore.
      for (const Player& player : players())
      {
         if (std::string(player.type) == "seaofgrain")
            continue; // needs a stored sample: testGrainClicks
         const int note = player.drum ? 0 : 57;
         bool onOff = true, retrigger = true, sameFrame = true, rapid = true, steal = true, stolen = true;
         // Several moments, so some of them fall on the peaks of the wave.
         for (int moment = 0; moment < 6; ++moment)
         {
            const int at = ms(60.0f) + moment * 37;
            onOff = onOff && playsClean(player, "on / off", { on(0, note), off(at, note) }, at + ms(200.0f), 1);
            // The same key again while it is down, and while it releases.
            retrigger = retrigger && playsClean(player, "retrigger", { on(0, note), on(at, note, 0.4f) }, at + ms(100.0f), 2);
            retrigger = retrigger && playsClean(player, "retrigger in the release", { on(0, note), off(at, note), on(at + 60, note) }, at + ms(100.0f), 2);
            sameFrame = sameFrame && playsClean(player, "note-off and note-on together", { on(0, note), off(at, note), on(at, note + (player.drum ? 0 : 7)) }, at + ms(100.0f), 2);
            rapid = rapid && playsClean(player, "off during the attack", { on(0, note), off(20 + moment * 7, note), on(70 + moment, note) }, ms(100.0f), 2);
            if (!player.drum)
            {
               // Twelve held notes on eight voices, the last four each taking one.
               std::vector<TimedEvent> many;
               for (int n = 0; n < 12; ++n)
                  many.push_back(on(n < 8 ? 0 : at + (n - 8) * 53, 48 + n));
               steal = steal && playsClean(player, "steal", many, at + ms(100.0f), 12);
               // The only voice that sounds, taken by a silent note: nothing covers the cut.
               std::vector<TimedEvent> alone;
               for (int n = 0; n < 9; ++n)
                  alone.push_back(on(n < 8 ? 0 : at, 57 + n, n == 0 ? 1.0f : 0.0f));
               steal = steal && playsClean(player, "steal the only sounding voice", alone, at + ms(100.0f), 1);
               Voice voice(player.type, player.controls, &toneSample());
               voice.play(alone, at + ms(100.0f));
               stolen = stolen && peakOf(voice.out[0], at + ms(10.0f), at + ms(100.0f)) < 1e-3f;
            }
         }
         const std::string label = player.label;
         TEST((label + ": note-on and note-off without a click").c_str(), onOff);
         TEST((label + ": retrigger without a click").c_str(), retrigger);
         TEST((label + ": one note replacing another without a click").c_str(), sameFrame);
         TEST((label + ": notes shorter than their attack without a click").c_str(), rapid);
         if (!player.drum)
         {
            TEST((label + ": stolen voices fade instead of being cut").c_str(), steal);
            TEST((label + ": a stolen voice is gone within 10 ms").c_str(), stolen);
         }
      }
   }

   /**
    * The summed limit above is loose for twelve voices. One voice at a time is not: every stolen or
    * retriggered voice alone, at the level it is cut at.
    */
   void testStealTail()
   {
      dsp::StealTail tail;
      tail.add(false, [](float* const* out, int count)
               {
                  std::fill(out[0], out[0] + count, 1.0f);
                  return count;
               });
      std::vector<float> audio(600, 0.0f);
      float* channels[2] = { audio.data(), nullptr };
      tail.mixInto(channels, 1, 100);
      // A second steal while the first still fades, of a voice that ends on its own.
      int asked = 0;
      tail.add(false, [&asked](float* const* out, int)
               {
                  std::fill(out[0], out[0] + 10, 0.25f);
                  return asked++ == 0 ? 10 : 0;
               });
      channels[0] = audio.data() + 100;
      tail.mixInto(channels, 1, 500);
      TEST("A steal tail starts at the voice's level and ends at zero",
           audio[0] > 0.999f && audio[99] > audio[120] && audio[256] == 0.0f && !tail.active());
      TEST("Overlapping steal tails add up", audio[100] > audio[99] + 0.24f && asked == 1);

      // One voice of the oscillator, cut at the top of its wave.
      Voice voice("oscillator", { { "volume", 1.0f } });
      std::vector<TimedEvent> events;
      for (int n = 0; n < 8; ++n)
         events.push_back(on(0, 24 + n, n == 0 ? 1.0f : 0.0f)); // 33 Hz, and seven silent ones
      const int peak = static_cast<int>(1.25f * kRate / 32.703f);
      events.push_back(on(peak, 90, 0.0f)); // takes the oldest: the only one that sounds
      voice.play(events, ms(100.0f));
      const float step = largestStep(voice.out[0]);
      TEST("The oldest voice is the one stolen, and it fades within 6 ms",
           peakOf(voice.out[0], peak + 256, ms(100.0f)) < 1e-6f && step < 0.015f &&
           std::fabs(voice.out[0][static_cast<size_t>(peak)]) > 0.99f);
   }

   void testGrainClicks()
   {
      auto& store = SampleStore::instance();
      const int id = store.count();
      store.adopt(id, std::make_shared<SampleBuffer>(sineSample(220.0f, ms(2000.0f)), 1, static_cast<int>(kRate), "click-grain", "g.wav"));
      const WasmModuleAdapter* adapter = WasmModuleAdapterRegistry::instance().find("seaofgrain");
      auto render = [&](const std::vector<TimedEvent>& events, int frames)
      {
         Voice voice("seaofgrain", { { "attack", 5.0f } });
         adapter->bindParams(1, { { "sampleHash", "click-grain" } }, voice.params.data());
         voice.play(events, frames);
         return std::pair{ peakOf(voice.out[0], 0, frames), std::max(largestStep(voice.out[0]), largestStep(voice.out[1])) };
      };
      const auto [peak, natural] = render({ on(0, 60) }, ms(400.0f));
      bool clean = peak > 0.01f;
      for (int moment = 0; moment < 6; ++moment)
      {
         const int at = ms(150.0f) + moment * 41;
         std::vector<TimedEvent> many;
         for (int n = 0; n < 12; ++n)
            many.push_back(on(n < 8 ? 0 : at + (n - 8) * 53, 55 + n));
         clean = clean && render({ on(0, 60), off(at, 60) }, ms(700.0f)).second < natural * 1.1f + 0.012f;
         clean = clean && render({ on(0, 60), on(at, 60) }, ms(400.0f)).second < 2.0f * natural * 1.1f + 0.012f;
         clean = clean && render(many, ms(400.0f)).second < 12.0f * natural * 1.3f + 0.012f;
      }
      TEST("seaofgrain: on, off, retrigger and steal without a click", clean);
   }

   // --- Graph helpers ---

   struct Patch
   {
      AudioGraphSnapshot graph;
      std::map<int, std::string> types;

      Patch() { graph.transportPlaying = true; }

      void add(int id, const char* type, const WasmControlMap& controls = {}, const WasmStringMap& extras = {})
      {
         appendAudioGraphNode(graph, id, type, true, controls, extras);
         types[id] = type;
      }

      void cable(int src, int dst, int srcPort = 0, int dstPort = 0)
      {
         auto conn = typed_connection(src, srcPort, dst, dstPort);
         auto& registry = WasmModuleAdapterRegistry::instance();
         conn.sourcePortType = registry.find(types[src])->outputPorts()[static_cast<size_t>(srcPort)].type;
         conn.destPortType = isParamPort(dstPort) ? PortType::Modulation
                                                  : registry.find(types[dst])->inputPorts()[static_cast<size_t>(dstPort)].type;
         graph.connections.push_back(conn);
      }

      void modulate(int src, int dst, const char* control, float depth)
      {
         const ParamDescriptor* param = findParam(WasmModuleAdapterRegistry::instance().find(types[dst])->paramTable(), control);
         cable(src, dst, 0, paramPort(param->id));
         graph.connections.back().modDepth = depth;
         graph.connections.back().modFlags = kModRouteBipolar;
      }

      const AudioProcessPlan& compile()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         return graph.processPlan;
      }

      /** Module ids of the envelopes the plan gives `sourceId`. */
      std::vector<int> envelopesOf(int sourceId)
      {
         std::vector<int> ids;
         const AudioProcessPlan& plan = compile();
         for (const PlanStep& step : plan.steps)
         {
            if (step.moduleId != sourceId)
               continue;
            for (int node : plan.releaseEnvelopesOf(step))
               ids.push_back(graph.nodes[static_cast<size_t>(node)].id);
         }
         return ids;
      }
   };

   /** A patch played by performance notes (QWERTY / MIDI in), whole blocks at a time. */
   struct Performance
   {
      static constexpr int kBlock = 128;
      AudioGraphEngine engine;
      AudioGraphSnapshot graph;
      std::vector<float> left;

      explicit Performance(Patch& patch)
      {
         patch.compile();
         graph = patch.graph;
         engine.prepareForBlock(kBlock, 128, 32);
         engine.resetClock();
         engine.prepareRuntimeStates(graph);
      }

      void note(int pitch, bool isOn)
      {
         AudioGraphEngine::NoteMessage message;
         message.pitch = pitch;
         message.velocity = isOn ? 1.0f : 0.0f;
         message.isNoteOn = isOn;
         engine.queueNote(message);
      }

      void render(float milliseconds)
      {
         float l[kBlock], r[kBlock];
         float* outputs[2] = { l, r };
         for (int done = 0; done < ms(milliseconds); done += kBlock)
         {
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(graph, outputs, 2, kBlock, kRate);
            gAudioCallbackActive.store(false, std::memory_order_release);
            left.insert(left.end(), l, l + kBlock);
         }
      }

      int now() const { return static_cast<int>(left.size()); }
   };

   const WasmControlMap kPlainOutput = { { "limit", 0.0f }, { "dcblock", 0.0f } };

   /** source -> adsr -> out, attack and decay short, sustain full. */
   Patch throughAdsr(const char* source, const WasmControlMap& controls, float releaseMs, float legato = 0.0f)
   {
      Patch patch;
      patch.add(1, source, controls);
      patch.add(2, "adsr", { { "attack", 5.0f }, { "decay", 5.0f }, { "sustain", 1.0f }, { "release", releaseMs }, { "legato", legato } });
      patch.add(3, "output", kPlainOutput);
      patch.cable(1, 2);
      patch.cable(2, 3);
      return patch;
   }

   // --- Release through an adsr ---

   void testReleaseThroughAdsr()
   {
      Patch patch = throughAdsr("oscillator", { { "volume", 0.8f } }, 400.0f);
      Performance play(patch);
      play.note(69, true);
      play.render(300.0f);
      play.note(69, false);
      const int lifted = play.now();
      play.render(600.0f);
      // The issue's reference: the envelope on a free-running tone, a straight line down over 400 ms.
      bool line = true;
      const float full = rmsOf(play.left, lifted - ms(100.0f), lifted);
      for (int window = 0; window < 4; ++window)
      {
         const float level = rmsOf(play.left, lifted + ms(100.0f) * window, lifted + ms(100.0f) * (window + 1));
         const float a = 1.0f - 0.25f * static_cast<float>(window);
         const float b = a - 0.25f;
         const float expected = full * std::sqrt((a * a + a * b + b * b) / 3.0f);
         line = line && std::fabs(level - expected) < 0.02f;
      }
      TEST("osc -> adsr: the 400 ms release is heard in full", line && full > 0.5f);
      TEST("osc -> adsr: silent once the release is over", peakOf(play.left, lifted + ms(410.0f), play.now()) < 1e-3f);
      const float natural = 0.8f * kTau * 440.0f / kRate;
      TEST("osc -> adsr: no step beyond the sine's own at any point", largestStep(play.left) < natural * 1.1f + 0.012f);
      play.note(69, true);
      play.render(100.0f);
      TEST("osc -> adsr: the next note plays at the same level",
           std::fabs(rmsOf(play.left, play.now() - ms(50.0f), play.now()) - full) < 0.02f);

      // A sampler in Loop and Gate modes, and a release turned while the patch plays.
      for (float mode : { 1.0f, 2.0f })
      {
         Voice voice("sampler", { { "mode", mode }, { "volume", 1.0f } }, &toneSample());
         voice.downstreamReleaseMs = 400.0f;
         voice.play({ on(0, 60), off(ms(100.0f), 60) }, ms(700.0f));
         TEST(mode == 1.0f ? "Sampler Loop rings for the downstream release, then ends"
                           : "Sampler Gate rings for the downstream release, then ends",
              rmsOf(voice.out[0], ms(450.0f), ms(490.0f)) > 0.5f && peakOf(voice.out[0], ms(530.0f), ms(700.0f)) < 1e-3f);
      }
      const WasmModuleAdapter* adsr = WasmModuleAdapterRegistry::instance().find("adsr");
      Performance turned(patch);
      turned.note(69, true);
      turned.render(100.0f);
      AdsrParams* live = reinterpret_cast<AdsrParams*>(turned.graph.paramsFor(turned.graph.nodes[1]));
      live->release = 1200.0f;
      turned.note(69, false);
      const int from = turned.now();
      turned.render(1400.0f);
      TEST("The ring follows the envelope's current release",
           adsr->voiceReleaseMs(live) == 1200.0f && rmsOf(turned.left, from + ms(800.0f), from + ms(900.0f)) > 0.1f &&
           largestStep(turned.left) < natural * 1.1f + 0.012f);

      // Without an envelope downstream a note ends in the oscillator's own 15 ms fade.
      Patch bare;
      bare.add(1, "oscillator", { { "volume", 0.8f } });
      bare.add(3, "output", kPlainOutput);
      bare.cable(1, 3);
      Performance direct(bare);
      direct.note(69, true);
      direct.render(100.0f);
      direct.note(69, false);
      const int end = direct.now();
      direct.render(100.0f);
      TEST("osc -> out: a note ends within 20 ms", peakOf(direct.left, end + ms(21.0f), direct.now()) < 1e-3f);
   }

   void testChordsThroughAdsr()
   {
      Patch patch = throughAdsr("oscillator", { { "volume", 0.3f } }, 500.0f);
      auto energyAt = [](const std::vector<float>& audio, int from, int count, float hz)
      {
         double re = 0.0, im = 0.0;
         for (int i = 0; i < count; ++i)
         {
            re += audio[static_cast<size_t>(from + i)] * std::cos(kTau * hz * static_cast<float>(i) / kRate);
            im += audio[static_cast<size_t>(from + i)] * std::sin(kTau * hz * static_cast<float>(i) / kRate);
         }
         return 2.0 * std::sqrt(re * re + im * im) / count;
      };
      // Keys of one chord never lift on the same frame: all of them still ring.
      Performance chord(patch);
      for (int pitch : { 57, 64, 69 })
         chord.note(pitch, true);
      chord.render(200.0f);
      for (int pitch : { 57, 64, 69 })
      {
         chord.note(pitch, false);
         chord.render(8.0f);
      }
      chord.render(300.0f);
      const int at = chord.now() - ms(150.0f);
      TEST("A chord lifted key by key rings as a chord",
           energyAt(chord.left, at, ms(100.0f), 220.0f) > 0.05 && energyAt(chord.left, at, ms(100.0f), 329.63f) > 0.05 &&
           energyAt(chord.left, at, ms(100.0f), 440.0f) > 0.05);

      // A key lifted while another stays down: its note goes, the held one stays at full level.
      Performance held(patch);
      held.note(57, true);
      held.note(69, true);
      held.render(200.0f);
      held.note(69, false);
      held.render(300.0f);
      const int late = held.now() - ms(100.0f);
      TEST("adsr: two keys down, one lifted: the held note keeps sounding",
           energyAt(held.left, late, ms(100.0f), 220.0f) > 0.28 && energyAt(held.left, late, ms(100.0f), 440.0f) < 0.01);
      held.note(57, false);
      const int lifted = held.now();
      held.render(700.0f);
      TEST("adsr: the last key lifted releases",
           rmsOf(held.left, lifted + ms(200.0f), lifted + ms(250.0f)) > 0.05f && peakOf(held.left, lifted + ms(520.0f), held.now()) < 1e-3f);

      // A note that is only ringing must not come back when the envelope opens for the next one.
      Performance next(patch);
      next.note(57, true);
      next.render(100.0f);
      next.note(57, false);
      next.render(50.0f);
      next.note(69, true);
      next.render(200.0f);
      TEST("A ringing note fades when the next one starts",
           energyAt(next.left, next.now() - ms(100.0f), ms(100.0f), 220.0f) < 0.01 &&
           energyAt(next.left, next.now() - ms(100.0f), ms(100.0f), 440.0f) > 0.28);
   }

   void testAdsrGate()
   {
      auto levels = [](const WasmControlMap& extra, const std::vector<TimedEvent>& events, int frames)
      {
         // The envelope on a constant input: its output is the level itself.
         AdsrModuleAdapter adapter;
         WasmControlMap controls = { { "attack", 20.0f }, { "decay", 20.0f }, { "sustain", 0.5f }, { "release", 100.0f } };
         for (const auto& [name, value] : extra)
            controls[name] = value;
         AdsrParams params{};
         adapter.fillParams(controls, &params);
         AdsrAdapterRuntimeState state{};
         std::vector<float> out(static_cast<size_t>(frames), 1.0f);
         size_t next = 0;
         for (int at = 0; at < frames;)
         {
            std::vector<WasmNoteEvent> now;
            while (next < events.size() && events[next].frame <= at)
               now.push_back(events[next++].note);
            const int count = next < events.size() ? events[next].frame - at : frames - at;
            WasmAudioProcessContext context;
            context.sampleRate = kRate;
            context.numSamples = count;
            context.notes = now.data();
            context.noteCount = static_cast<int>(now.size());
            adapter.processMono(&state, &params, out.data() + at, context);
            at += count;
         }
         return out;
      };
      const auto at = [](const std::vector<float>& level, float milliseconds)
      {
         return level[static_cast<size_t>(ms(milliseconds))];
      };

      const auto held = levels({}, { on(0, 60), on(ms(10.0f), 64), off(ms(100.0f), 60), off(ms(200.0f), 64) }, ms(400.0f));
      TEST("adsr stays open while any key is down, and releases on the last",
           std::fabs(at(held, 190.0f) - 0.5f) < 1e-3f && std::fabs(at(held, 250.0f) - 0.25f) < 0.01f && at(held, 310.0f) == 0.0f);

      const auto again = levels({}, { on(0, 60), off(ms(100.0f), 60), on(ms(150.0f), 60) }, ms(300.0f));
      TEST("adsr retriggers from its current level",
           largestStep(again) < 1.5f / static_cast<float>(ms(20.0f)) && at(again, 151.0f) > 0.25f && at(again, 171.0f) > 0.97f);
      const auto second = levels({}, { on(0, 60), on(ms(100.0f), 64) }, ms(200.0f));
      const auto legato = levels({ { "legato", 1.0f } }, { on(0, 60), on(ms(100.0f), 64), off(ms(150.0f), 60) }, ms(200.0f));
      TEST("adsr: a second key retriggers without legato and does not with it",
           at(second, 120.0f) > 0.95f && std::fabs(at(legato, 120.0f) - 0.5f) < 1e-3f && std::fabs(at(legato, 190.0f) - 0.5f) < 1e-3f);
      const auto detached = levels({ { "legato", 1.0f } }, { on(0, 60), off(ms(100.0f), 60), on(ms(150.0f), 64) }, ms(200.0f));
      TEST("adsr: legato still retriggers a detached note", at(detached, 170.0f) > 0.95f);

      // The same bookkeeping in the envelope modulator, with two gestures on one pitch.
      HeldNotes notes;
      WasmNoteEvent finger{ 60, 1.0f, true };
      finger.noteId = 7;
      WasmNoteEvent key{ 60, 1.0f, true };
      TEST("Held notes tell two gestures on one pitch apart",
           notes.apply(finger) == HeldNotes::Change::Pressed && notes.apply(key) == HeldNotes::Change::Pressed && notes.count() == 2 &&
           notes.apply({ 60, 0.0f, false }) == HeldNotes::Change::Lifted && notes.apply({ 60, 0.0f, false }) == HeldNotes::Change::None);
      finger.velocity = 0.0f;
      TEST("A note-on with velocity 0 lifts its note", notes.apply(finger) == HeldNotes::Change::LastLifted);
   }

   // --- Which envelope a source rings for ---

   void testReleasePlan()
   {
      Patch direct = throughAdsr("oscillator", {}, 400.0f);
      TEST("Plan: osc -> adsr -> out rings for the adsr", direct.envelopesOf(1) == std::vector<int>{ 2 });
      std::vector<uint8_t> bytes;
      encodeAudioGraphSnapshot(direct.graph, bytes);
      AudioGraphSnapshot decoded;
      std::string error;
      TEST("Release envelopes survive the codec",
           decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error) &&
           decoded.processPlan.releaseEnvelopeNodes == direct.graph.processPlan.releaseEnvelopeNodes &&
           decoded.processPlan.steps[0].releaseEnvelopes.count == direct.graph.processPlan.steps[0].releaseEnvelopes.count);
      direct.graph.processPlan.releaseEnvelopeNodes[0] = 99;
      encodeAudioGraphSnapshot(direct.graph, bytes);
      TEST("A release envelope outside the graph is refused", !decodeAudioGraphSnapshot(bytes.data(), bytes.size(), decoded, error));

      // Through effects, and the longest of two parallel envelopes.
      Patch far;
      far.add(1, "oscillator");
      far.add(2, "filter");
      far.add(3, "adsr", { { "release", 100.0f } });
      far.add(4, "adsr", { { "release", 900.0f } });
      far.add(5, "output");
      far.cable(1, 2);
      far.cable(2, 3);
      far.cable(1, 4);
      far.cable(3, 5);
      far.cable(4, 5);
      TEST("Plan: every envelope between a source and the Output counts", (far.envelopesOf(1) == std::vector<int>{ 3, 4 }));
      far.cable(1, 5);
      TEST("Plan: a source also heard around its envelope does not ring", far.envelopesOf(1).empty());

      // Notes: an envelope closed by other notes is not this source's.
      Patch notes;
      notes.add(1, "notesequencer");
      notes.add(2, "notesequencer");
      notes.add(3, "chorder");
      notes.add(4, "oscillator");
      notes.add(5, "adsr");
      notes.add(6, "output");
      notes.cable(4, 5);
      notes.cable(5, 6);
      notes.cable(1, 4);
      TEST("Plan: an envelope played by other notes does not count", notes.envelopesOf(4).empty());
      notes.cable(2, 5, 0, 1);
      TEST("Plan: nor one on another sequencer", notes.envelopesOf(4).empty());
      notes.graph.connections.pop_back();
      notes.cable(1, 3);
      notes.cable(3, 5, 0, 1);
      TEST("Plan: one behind a note effect on the same sequencer does", notes.envelopesOf(4) == std::vector<int>{ 5 });

      // An oscillator bending the frequency of another one that goes through the envelope.
      Patch bend = throughAdsr("oscillator", {}, 400.0f);
      bend.add(4, "oscillator");
      bend.modulate(4, 1, "frequency", 0.1f);
      TEST("Plan: a source used as modulation rings as long as what it modulates", bend.envelopesOf(4) == std::vector<int>{ 2 });
      TEST("Plan: only note-driven sources get envelopes", bend.envelopesOf(2).empty());
   }

   void testRecabling()
   {
      Voice voice("oscillator", { { "volume", 0.8f } });
      voice.noteSourceKey = 5;
      voice.play({ on(0, 60) }, ms(100.0f));
      const bool sounding = rmsOf(voice.out[0], ms(50.0f), ms(100.0f)) > 0.4f;
      voice.noteSourceKey = 9;
      voice.play({}, ms(100.0f));
      TEST("A note held when its cable is replaced ends", sounding && peakOf(voice.out[0], ms(121.0f), ms(200.0f)) < 1e-3f &&
                                                          largestStep(voice.out[0]) < 0.04f);

      Patch patch;
      patch.add(1, "notesequencer");
      patch.add(2, "notesequencer");
      patch.add(3, "oscillator");
      patch.add(4, "output");
      patch.cable(3, 4);
      auto keyOf = [&patch]
      {
         for (const PlanStep& step : patch.compile().steps)
         {
            if (step.moduleId == 3)
               return step.noteSourceKey;
         }
         return 0u;
      };
      const uint32_t none = keyOf();
      patch.cable(1, 3);
      const uint32_t first = keyOf();
      const uint32_t same = keyOf();
      patch.cable(2, 3);
      const uint32_t both = keyOf();
      patch.graph.connections.erase(patch.graph.connections.begin() + 1);
      TEST("The note source key names the cables", none == 0 && first != 0 && first == same && both != first && keyOf() != first && keyOf() != both);
   }

   // --- Sampler ---

   void testSamplerEnds()
   {
      // The issue's case: looped notes used to pile up until every voice was taken.
      Voice voice("sampler", { { "mode", 1.0f }, { "volume", 1.0f } }, &toneSample());
      std::vector<TimedEvent> phrase;
      for (int n = 0; n < 24; ++n)
      {
         phrase.push_back(on(ms(50.0f) * n, 60));
         phrase.push_back(off(ms(50.0f) * n + ms(40.0f), 60));
      }
      voice.play(phrase, ms(50.0f) * 24 + ms(200.0f));
      const float first = rmsOf(voice.out[0], ms(5.0f), ms(40.0f));
      const float last = rmsOf(voice.out[0], ms(1155.0f), ms(1190.0f));
      TEST("Looped notes end at their note-off and do not pile up", std::fabs(first - last) < 0.03f && first > 0.5f);
      TEST("The loop is silent after the last note-off", peakOf(voice.out[0], ms(1190.0f) + ms(25.0f), ms(1400.0f)) < 1e-3f);

      Voice slow("sampler", { { "mode", 1.0f }, { "volume", 1.0f }, { "release", 1000.0f } }, &toneSample());
      slow.play({ on(0, 60), off(ms(100.0f), 60) }, ms(1500.0f));
      TEST("The sampler's release control sets how long it takes",
           peakOf(slow.out[0], ms(300.0f), ms(320.0f)) > 0.1f && peakOf(slow.out[0], ms(300.0f), ms(320.0f)) < 0.4f &&
           peakOf(slow.out[0], ms(1450.0f), ms(1500.0f)) < 1e-3f);

      // A one-shot plays out whatever the key does, and the same pad twice overlaps.
      const SampleBuffer shot(sineSample(220.0f, ms(300.0f)), 1, static_cast<int>(kRate), "click-shot", "s.wav");
      Voice pad("sampler", { { "mode", 0.0f }, { "volume", 0.5f } }, &shot);
      pad.play({ on(0, 60), off(ms(20.0f), 60), on(ms(100.0f), 60) }, ms(500.0f));
      TEST("A one-shot ignores its note-off", rmsOf(pad.out[0], ms(50.0f), ms(90.0f)) > 0.25f);
      TEST("One-shots overlap and end with the sample",
           peakOf(pad.out[0], ms(150.0f), ms(290.0f)) > 0.6f && peakOf(pad.out[0], ms(410.0f), ms(500.0f)) == 0.0f);
   }

   void testLoopCrossfade()
   {
      // A loop of 41.3 cycles: the wave jumps at the loop point.
      const float hz = 220.0f;
      const int length = static_cast<int>(41.3f * kRate / hz);
      const int frames = static_cast<int>(toneSample().frameCount());
      auto controls = [&](int start, float fadeMs)
      {
         return WasmControlMap{ { "mode", 1.0f }, { "volume", 1.0f }, { "loopStart", static_cast<float>(start) / static_cast<float>(frames) }, { "loopEnd", static_cast<float>(start + length) / static_cast<float>(frames) }, { "loopCrossfade", fadeMs } };
      };
      const float natural = 0.8f * kTau * hz / kRate;
      auto stepOf = [&](int start, float fadeMs)
      {
         Voice voice("sampler", controls(start, fadeMs), &toneSample());
         voice.play({ on(0, 60) }, 4 * length);
         return largestStep(voice.out[0]);
      };
      const int inside = ms(500.0f);
      TEST("A loop without a crossfade jumps at the loop point", stepOf(inside, 0.0f) > 10.0f * natural);
      TEST("The loop crossfade removes the jump", stepOf(inside, 20.0f) < 1.3f * natural);
      TEST("Also for a loop from the start of the file", stepOf(0, 20.0f) < 1.3f * natural);
      TEST("And one longer than the loop, which is clamped to it", stepOf(inside, 500.0f) < 1.3f * natural && stepOf(0, 500.0f) < 1.3f * natural);

      const auto preroll = dsp::SampleLoop::make(1000, 1400, 100);
      const auto clamped = dsp::SampleLoop::make(1000, 1400, 9000);
      const auto head = dsp::SampleLoop::make(0, 400, 100);
      const auto headClamped = dsp::SampleLoop::make(0, 400, 9000);
      TEST("A crossfade with room before the loop keeps the loop's length", preroll.period == 400 && preroll.fade == 100 && clamped.fade == 400 && clamped.period == 400);
      TEST("Without room it takes it from the loop, at most half", head.period == 300 && head.fade == 100 && headClamped.fade == 200 && headClamped.period == 200);
      const auto one = dsp::SampleLoop::make(64, 64, 10);
      TEST("The shortest loop is one frame", one.period >= 1 && one.start() == 63 && one.fade <= 1);

      // A loop of whole cycles is seamless at any pitch: the kernel reads across the loop point.
      const SampleBuffer cycles(sineSample(kRate / 100.0f, 100 * 30), 1, static_cast<int>(kRate), "click-cycles", "c.wav");
      for (int pitch : { 55, 60, 67, 79 })
      {
         Voice voice("sampler", { { "mode", 1.0f }, { "volume", 1.0f } }, &cycles);
         voice.play({ on(0, pitch) }, ms(400.0f));
         const double w = kTau / 100.0 * std::pow(2.0, (pitch - 60) / 12.0);
         // A sine satisfies x[n+1] + x[n-1] = 2 cos(w) x[n]: any seam breaks it.
         float worst = 0.0f;
         for (size_t i = 200; i + 1 < voice.out[0].size(); ++i)
            worst = std::max(worst, static_cast<float>(std::fabs(voice.out[0][i + 1] + voice.out[0][i - 1] - 2.0 * std::cos(w) * voice.out[0][i])));
         char name[96];
         snprintf(name, sizeof(name), "A loop of whole cycles is seamless at pitch %d (%.5f)", pitch, worst);
         TEST(name, worst < 2e-3f);
      }
   }

   void testSamplerInterpolation()
   {
      auto spectrumLevel = [](const std::vector<float>& audio, float hz)
      {
         const int from = 2000, count = 16000;
         double re = 0.0, im = 0.0, norm = 0.0;
         for (int i = 0; i < count; ++i)
         {
            const double window = 0.5 - 0.5 * std::cos(kTau * i / count);
            const double phase = 2.0 * 3.14159265358979 * hz * i / kRate;
            re += window * audio[static_cast<size_t>(from + i)] * std::cos(phase);
            im += window * audio[static_cast<size_t>(from + i)] * std::sin(phase);
            norm += window;
         }
         return 20.0 * std::log10(2.0 * std::sqrt(re * re + im * im) / norm + 1e-12);
      };
      auto playTone = [](float hz, int pitch)
      {
         const SampleBuffer tone(sineSample(hz, ms(1500.0f), 1.0f), 1, static_cast<int>(kRate), "click-hz", "hz.wav");
         Voice voice("sampler", { { "mode", 0.0f }, { "volume", 1.0f } }, &tone);
         voice.play({ on(0, pitch) }, ms(600.0f));
         return voice.out[0];
      };
      {
         const SampleBuffer& tone = toneSample();
         Voice voice("sampler", { { "mode", 0.0f }, { "volume", 1.0f } }, &tone);
         voice.play({ on(0, 60) }, ms(1000.0f));
         TEST("At its own pitch the sampler plays the file bit for bit",
              std::equal(voice.out[0].begin(), voice.out[0].end(), tone.channelData(0)));
      }
      // An octave down, linear interpolation would image 5 kHz content at 21.5 kHz with -31 dB.
      const auto down = playTone(5000.0f, 48);
      TEST("Pitched down: images at least 45 dB below the tone",
           std::fabs(spectrumLevel(down, 2500.0f)) < 1.0 && spectrumLevel(down, 21500.0f) < -45.0);
      // An octave up, 17 kHz lands at 34 kHz: past Nyquist, it would fold to 14 kHz at full level.
      const auto up = playTone(17000.0f, 72);
      TEST("Pitched up: what would alias is filtered out", spectrumLevel(up, 14000.0f) < -35.0);
      const auto kept = playTone(4000.0f, 72);
      TEST("Pitched up: what fits is kept", std::fabs(spectrumLevel(kept, 8000.0f)) < 0.5);
      const auto extreme = playTone(300.0f, 127);
      TEST("The highest key on a low root stays finite", std::all_of(extreme.begin(), extreme.end(), [](float s)
                                                                     {
                                                                        return std::isfinite(s) && std::fabs(s) < 1.5f;
                                                                     }));
   }

   // --- Oscillator controls ---

   void testOscillatorControls()
   {
      auto play = [](const WasmControlMap& controls)
      {
         auto voice = std::make_unique<Voice>("oscillator", controls);
         voice->play({ on(0, 57) }, ms(500.0f));
         return voice;
      };
      const auto plain = play({ { "waveform", 2.0f }, { "volume", 0.5f } });
      const auto same = play({ { "waveform", 2.0f }, { "volume", 0.5f }, { "detune", 60.0f }, { "spread", 1.0f } });
      TEST("With one oscillator detune and spread do nothing, and the output is mono",
           plain->out[0] == same->out[0] && same->out[0] == same->out[1]);

      // After the attack: the plain square, sample for sample as dsp::blepSample makes it.
      float phase = 0.0f;
      float worst = 0.0f;
      const float hz = 220.0f;
      for (int i = 0; i < 4800; ++i)
      {
         const float expected = 0.5f * dsp::blepSample(dsp::Waveform::Square, phase, hz / kRate);
         if (i > 200)
            worst = std::max(worst, std::fabs(plain->out[0][static_cast<size_t>(i)] - expected));
         phase = std::fmod(phase + kTau * hz / kRate, kTau);
      }
      TEST("The defaults are the plain waveform from phase 0", worst < 2e-3f);

      auto highPart = [](const std::vector<float>& audio)
      {
         int high = 0;
         for (size_t i = 2400; i < audio.size(); ++i)
            high += audio[i] > 0.0f ? 1 : 0;
         return static_cast<float>(high) / static_cast<float>(audio.size() - 2400);
      };
      const auto narrow = play({ { "waveform", 2.0f }, { "pulseWidth", 0.2f } });
      const auto wide = play({ { "waveform", 2.0f }, { "pulseWidth", 0.8f } });
      TEST("Pulse width is the part of the cycle that is high",
           std::fabs(highPart(plain->out[0]) - 0.5f) < 0.02f && std::fabs(highPart(narrow->out[0]) - 0.2f) < 0.02f &&
           std::fabs(highPart(wide->out[0]) - 0.8f) < 0.02f);

      const auto unison = play({ { "waveform", 1.0f }, { "volume", 0.5f }, { "unison", 7.0f }, { "detune", 15.0f }, { "spread", 0.8f } });
      const auto single = play({ { "waveform", 1.0f }, { "volume", 0.5f } });
      const float ratio = rmsOf(unison->out[0], 2400, 24000) / rmsOf(single->out[0], 2400, 24000);
      TEST("Seven oscillators are stereo and about as loud as one", unison->out[0] != unison->out[1] && ratio > 0.6f && ratio < 1.6f);
      const auto centred = play({ { "waveform", 1.0f }, { "unison", 7.0f }, { "spread", 0.0f } });
      TEST("Unison without spread is mono", centred->out[0] == centred->out[1] && centred->out[0] != single->out[0]);
      const auto repeat = play({ { "waveform", 1.0f }, { "volume", 0.5f }, { "unison", 7.0f }, { "detune", 15.0f }, { "spread", 0.8f } });
      TEST("Unison renders the same every time", repeat->out[0] == unison->out[0] && repeat->out[1] == unison->out[1]);

      // From the free-running tone to the first note.
      Patch patch;
      patch.add(1, "oscillator", { { "volume", 0.8f }, { "frequency", 220.0f } });
      patch.add(2, "output", kPlainOutput);
      patch.cable(1, 2);
      Performance performance(patch);
      performance.render(101.0f);
      performance.note(57, true);
      performance.render(100.0f);
      TEST("The first note takes over from the free-running tone without a click",
           largestStep(performance.left) < 2.0f * 0.8f * kTau * 220.0f / kRate * 1.1f + 0.012f);
   }

   /** Params added since patches were saved: ids only ever grow, and an old patch gets the old sound. */
   void testParamIds()
   {
      auto& registry = WasmModuleAdapterRegistry::instance();
      auto starts = [&registry](const char* type, const std::vector<std::string>& names)
      {
         const ParamTable table = registry.find(type)->paramTable();
         bool same = table.size() >= names.size();
         for (size_t i = 0; same && i < names.size(); ++i)
            same = table[i].name == names[i] && table[i].id == i;
         return same;
      };
      const bool oscillatorIds =
      starts("oscillator", { "frequency", "volume", "waveform", "pressureTarget", "pressureAmount", "slideTarget", "slideAmount",
                             "pulseWidth", "unison", "detune", "spread" });
      const bool adsrIds = starts("adsr", { "attack", "decay", "sustain", "release", "legato" });
      const bool samplerIds =
      starts("sampler", { "volume", "start", "end", "loopStart", "loopEnd", "mode", "root", "pressureTarget", "pressureAmount",
                          "slideTarget", "slideAmount", "release", "loopCrossfade" });
      TEST("oscillator param ids are appended", oscillatorIds);
      TEST("adsr param ids are appended", adsrIds);
      TEST("sampler param ids are appended", samplerIds);
      const OscillatorParams osc;
      const AdsrParams adsr;
      const SamplerParams sampler;
      TEST("A patch without the new controls gets one plain oscillator, no legato and no crossfade",
           osc.unison == 1 && osc.pulseWidth == 0.5f && !adsr.legato && sampler.loopCrossfade == 0.0f);
   }

   /** The hand-drawn panels hold the new controls and let the pointer reach them. */
   void testPanels()
   {
      auto& factory = ModuleFactory::instance();
      auto panelWith = [&factory](const char* type, const char* name, float value)
      {
         auto module = factory.createModule(type, 1);
         module->setPosition(40.0f, 30.0f);
         module->setControlValue(name, value);
         return module;
      };
      const bool kept = panelWith("oscillator", "pulseWidth", 0.3f)->getControlValue("pulseWidth") == 0.3f &&
                        panelWith("oscillator", "unison", 5.0f)->getControlValue("unison") == 5.0f &&
                        panelWith("oscillator", "detune", 33.0f)->getControlValue("detune") == 33.0f &&
                        panelWith("oscillator", "spread", 0.9f)->getControlValue("spread") == 0.9f &&
                        panelWith("adsr", "legato", 1.0f)->getControlValue("legato") == 1.0f &&
                        panelWith("sampler", "release", 700.0f)->getControlValue("release") == 700.0f &&
                        panelWith("sampler", "loopCrossfade", 25.0f)->getControlValue("loopCrossfade") == 25.0f;
      TEST("Panels keep the new controls", kept);
      TEST("Panels start at the adapters' defaults",
           factory.createModule("oscillator", 1)->getControlValue("unison") == 1.0f &&
           factory.createModule("sampler", 1)->getControlValue("release") == kDeclickReleaseMs);

      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
      auto osc = panelWith("oscillator", "waveform", 0.0f);
      TEST("The oscillator hides what does nothing",
           osc->controlRect("unison", x, y, w, h) && !osc->controlRect("detune", x, y, w, h) &&
           !osc->controlRect("spread", x, y, w, h) && !osc->controlRect("pulseWidth", x, y, w, h));
      osc->setControlValue("waveform", 2.0f);
      const bool width = osc->controlRect("pulseWidth", x, y, w, h);
      osc->controlRect("unison", x, y, w, h);
      osc->handleMouseDown(x + w / 6.0f, y + 4.0f); // 2 of 1..7
      osc->handleMouseUp();
      TEST("A click sets unison and brings up detune and spread",
           width && osc->getControlValue("unison") == 2.0f && osc->controlRect("detune", x, y, w, h) &&
           osc->controlRect("spread", x, y, w, h));
      osc->controlRect("detune", x, y, w, h);
      osc->handleMouseDown(x + 4.0f, y + 4.0f);
      osc->handleMouseDrag(x + w * 0.3f, y + 4.0f, 0.0f, 0.0f); // 30 of 0..100
      osc->handleMouseUp();
      TEST("A drag across raises detune", std::fabs(osc->getControlValue("detune") - 30.0f) < 0.01f);

      auto adsr = panelWith("adsr", "legato", 0.0f);
      const bool found = adsr->controlRect("legato", x, y, w, h);
      adsr->handleMouseDown(x + 4.0f, y + 4.0f);
      adsr->handleMouseUp();
      const bool on = adsr->getControlValue("legato") == 1.0f;
      adsr->handleMouseDown(x + 4.0f, y + 4.0f);
      adsr->handleMouseUp();
      TEST("A click turns legato on and off", found && on && adsr->getControlValue("legato") == 0.0f);
      auto sampler = factory.createModule("sampler", 1);
      TEST("The sampler's release and crossfade are on its panel",
           sampler->controlRect("release", x, y, w, h) && sampler->controlRect("loopCrossfade", x, y, w, h) &&
           sampler->controlRect("pressureTarget", x, y, w, h));
   }
}

void test_voice_clicks()
{
   printf("\n=== Voice Clicks and Releases ===\n");
   testClicks();
   testStealTail();
   testGrainClicks();
   testReleaseThroughAdsr();
   testChordsThroughAdsr();
   testAdsrGate();
   testReleasePlan();
   testRecabling();
   testSamplerEnds();
   testLoopCrossfade();
   testSamplerInterpolation();
   testOscillatorControls();
   testParamIds();
   testPanels();
}
