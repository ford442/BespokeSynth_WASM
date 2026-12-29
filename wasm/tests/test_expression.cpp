// Per-note expression (NoteExpression.h): note ids through the engine, the note processors and the
// synths, the expression targets, pressuretocv / slidetocv, the worklet wire, and a recorded MPE
// gesture that must render the same live, in the worklet engine and offline.
#include "test_common.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioWorkletEngine.h"
#include "BespokeWasm/MidiOutWire.h"
#include "BespokeWasm/adapters/CapoModuleAdapter.h"
#include <fstream>
#include <sstream>

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
int bespoke_audio_apply_snapshot(const unsigned char* bytes, int length, int reset);
void bespoke_audio_apply_events(const int* words, int count);
void bespoke_audio_process(float* left, float* right, int frames, double blockFrame);
void bespoke_audio_set_midi_out_capture(int enabled);
int bespoke_audio_drain_midi_out(int* out, int maxEvents);
}

/**
 * The performance a golden render plays, one event per line, times in seconds from the start:
 *   on <time> <id> <channel> <pitch> <velocity> <bend> <pressure> <slide>
 *   off <time> <id> <channel> <pitch>
 *   expression <time> <id> <bend> <pressure> <slide>
 * Written from a raw MIDI recording by tests/unit/mpeGesture.test.ts.
 */
bool loadPerformance(const char* path, std::vector<AudioGraphEngine::NoteMessage>& out)
{
   std::ifstream in(path);
   std::string line;
   while (std::getline(in, line))
   {
      std::istringstream words(line);
      std::string kind;
      AudioGraphEngine::NoteMessage note;
      note.velocity = 0.0f;
      words >> kind >> note.timestamp >> note.noteId;
      if (kind == "expression")
         note.isExpression = true;
      else
         words >> note.channel >> note.pitch;
      if (kind == "on")
      {
         note.isNoteOn = true;
         words >> note.velocity;
      }
      if (kind != "off")
         words >> note.expression.pitchBend >> note.expression.pressure >> note.expression.slide;
      if (!words)
         return false;
      out.push_back(note);
   }
   return !out.empty();
}

namespace
{
   using NoteMessage = AudioGraphEngine::NoteMessage;
   constexpr float kRate = 44100.0f;
   /** AudioContext frame the rigs start at, so every timestamp is above 0 (0 means untimed). */
   constexpr int64_t kStartFrame = 44100;

   NoteExpression bent(float semitones)
   {
      return { semitones, 0.0f, 0.0f };
   }
   NoteExpression pressed(float pressure)
   {
      return { 0.0f, pressure, 0.0f };
   }
   NoteExpression slid(float slide)
   {
      return { 0.0f, 0.0f, slide };
   }

   float hzOf(float pitch)
   {
      return 440.0f * std::exp2((pitch - 69.0f) / 12.0f);
   }

   struct Rig
   {
      AudioGraphSnapshot graph;
      AudioGraphEngine engine;
      int block;
      int64_t frame = kStartFrame;
      std::vector<float> out;

      explicit Rig(int blockSize = 512)
      : block(blockSize)
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
      }

      Rig& add(int id, const char* type, const WasmControlMap& controls = {}, const WasmStringMap& extras = {})
      {
         appendAudioGraphNode(graph, id, type, true, controls, extras);
         return *this;
      }

      Rig& cable(int src, int srcPort, int dst, int dstPort, PortType type)
      {
         graph.connections.push_back({ src, srcPort, dst, dstPort, type, type });
         return *this;
      }

      /** Plans the graph and renders a block, so what is queued next is live playing. */
      bool prepare()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         engine.prepareForBlock(block, 128, 32);
         engine.prepareRuntimeStates(graph);
         render(block);
         out.clear();
         return graph.processPlan.valid;
      }

      double now(int framesAhead = 0) const { return static_cast<double>(frame + framesAhead) / kRate; }

      void on(int noteId, int pitch, const NoteExpression& expression = {}, double timestamp = 0.0)
      {
         NoteMessage note;
         note.noteId = noteId;
         note.pitch = pitch;
         note.velocity = 0.8f;
         note.isNoteOn = true;
         note.expression = expression;
         note.timestamp = timestamp;
         engine.queueNote(note);
      }

      void off(int noteId, int pitch, double timestamp = 0.0)
      {
         NoteMessage note;
         note.noteId = noteId;
         note.pitch = pitch;
         note.velocity = 0.0f;
         note.timestamp = timestamp;
         engine.queueNote(note);
      }

      void express(int noteId, const NoteExpression& expression, double timestamp = 0.0)
      {
         NoteMessage note;
         note.noteId = noteId;
         note.isExpression = true;
         note.expression = expression;
         note.timestamp = timestamp;
         engine.queueNote(note);
      }

      void render(int frames)
      {
         std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
         float* channels[2] = { l.data(), r.data() };
         for (int done = 0; done < frames; done += block)
         {
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(graph, channels, 2, block, kRate, now());
            gAudioCallbackActive.store(false, std::memory_order_release);
            out.insert(out.end(), l.begin(), l.end());
            frame += block;
         }
      }

      /** Renders `frames`, and returns just those. */
      std::vector<float> hear(int frames)
      {
         out.clear();
         render(frames);
         return out;
      }
   };

   /** |DFT| at `hz` over a Hann window, a sine of amplitude 1 reading about 1. */
   float level(const std::vector<float>& signal, float hz)
   {
      const double w = 2.0 * 3.14159265358979323846 / static_cast<double>(signal.size());
      double re = 0.0;
      double im = 0.0;
      for (size_t i = 0; i < signal.size(); ++i)
      {
         const double windowed = signal[i] * (1.0 - std::cos(w * static_cast<double>(i)));
         const double phase = 2.0 * 3.14159265358979323846 * hz * static_cast<double>(i) / kRate;
         re += windowed * std::cos(phase);
         im += windowed * std::sin(phase);
      }
      return static_cast<float>(2.0 * std::sqrt(re * re + im * im) / static_cast<double>(signal.size()));
   }

   constexpr size_t kWindow = 8192;

   /** Mean level at `pitch` over windows: overlapping grains fade in and out of phase with each other. */
   float meanLevel(const std::vector<float>& signal, float pitch)
   {
      double power = 0.0;
      size_t windows = 0;
      for (size_t from = 0; from + kWindow <= signal.size(); from += kWindow, ++windows)
      {
         const auto begin = signal.begin() + static_cast<long>(from);
         power += std::pow(level({ begin, begin + static_cast<long>(kWindow) }, hzOf(pitch)), 2.0);
      }
      return static_cast<float>(std::sqrt(power / std::max<double>(1.0, static_cast<double>(windows))));
   }

   float peakOf(const std::vector<float>& signal)
   {
      float peak = 0.0f;
      for (float v : signal)
         peak = std::max(peak, std::fabs(v));
      return peak;
   }

   /** Mean absolute sample step over the mean level: rises with brightness, not with volume. */
   float brightness(const std::vector<float>& signal)
   {
      double steps = 0.0;
      double sum = 0.0;
      for (size_t i = 1; i < signal.size(); ++i)
      {
         steps += std::fabs(signal[i] - signal[i - 1]);
         sum += std::fabs(signal[i]);
      }
      return static_cast<float>(steps / std::max(1e-9, sum));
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

   constexpr const char* kSineHash = "expression-test-sine";
   constexpr const char* kHalvesHash = "expression-test-halves";

   /** Three seconds of middle C, and the same with its second half two octaves up. */
   void adoptTestSamples()
   {
      auto& store = SampleStore::instance();
      store.setDeviceSampleRate(44100);
      std::vector<float> sine(44100 * 3);
      for (size_t i = 0; i < sine.size(); ++i)
         sine[i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * hzOf(60) * static_cast<double>(i) / kRate));
      std::vector<float> halves = sine;
      for (size_t i = halves.size() / 2; i < halves.size(); ++i)
         halves[i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * hzOf(84) * static_cast<double>(i) / kRate));
      store.adopt(9001, std::make_shared<SampleBuffer>(std::move(sine), 1, 44100, kSineHash, "sine.wav"));
      store.adopt(9002, std::make_shared<SampleBuffer>(std::move(halves), 1, 44100, kHalvesHash, "halves.wav"));
   }

   struct SynthCase
   {
      const char* type;
      WasmControlMap controls;
      WasmStringMap extras;
      /** Windows a level is averaged over. */
      int windows = 1;
   };

   std::vector<SynthCase> synthCases()
   {
      return {
         { "oscillator", { { "volume", 0.3f } }, {} },
         { "fmsynth", { { "volume", 0.3f }, { "mod", 0.0f }, { "mod2", 0.0f }, { "phase0", 0.0f } }, {} },
         { "karplusstrong", { { "volume", 0.5f }, { "feedback", 0.999f } }, {} },
         { "sampler", { { "volume", 0.3f }, { "root", 60.0f } }, { { "sampleHash", kSineHash } } },
         { "seaofgrain",
           { { "volume", 0.5f }, { "posRandom", 20.0f }, { "spacingRandom", 1.0f }, { "width", 0.0f }, { "root", 60.0f }, { "lenMs", 200.0f }, { "attack", 1.0f }, { "release", 5.0f } },
           { { "sampleHash", kSineHash } },
           8 },
      };
   }

   WasmControlMap with(WasmControlMap controls, const WasmControlMap& more)
   {
      for (const auto& [name, value] : more)
         controls[name] = value;
      return controls;
   }

   void addVoice(Rig& rig, const SynthCase& synth, const WasmControlMap& more = {})
   {
      rig.add(1, synth.type, with(synth.controls, more), synth.extras)
      .add(2, "output", { { "dcblock", 0.0f } })
      .cable(1, 0, 2, 0, PortType::Audio);
   }

   void sineRig(Rig& rig)
   {
      addVoice(rig, synthCases()[0]);
      rig.prepare();
   }
}

void test_note_expression_engine()
{
   printf("\n=== Per-Note Expression: Engine ===\n");
   adoptTestSamples();

   for (const SynthCase& synth : synthCases())
   {
      Rig rig;
      addVoice(rig, synth);
      rig.prepare();
      rig.on(1, 60);
      rig.on(2, 64);
      rig.on(3, 67);
      rig.render(4096);
      const int frames = synth.windows * static_cast<int>(kWindow);
      const auto before = rig.hear(frames);
      rig.express(2, bent(2.0f));
      rig.render(synth.windows > 1 ? 16384 : 4096); // grains already sounding finish at their old pitch
      const auto after = rig.hear(frames);
      const float low[2] = { meanLevel(before, 60), meanLevel(after, 60) };
      const float mid[2] = { meanLevel(before, 64), meanLevel(after, 64) };
      const float raised[2] = { meanLevel(before, 66), meanLevel(after, 66) };
      const float high[2] = { meanLevel(before, 67), meanLevel(after, 67) };
      printf("  %-13s C %.3f->%.3f  E %.3f->%.3f  F# %.3f->%.3f  G %.3f->%.3f\n", synth.type, low[0], low[1], mid[0],
             mid[1], raised[0], raised[1], high[0], high[1]);
      TEST((std::string(synth.type) + ": bending one note of a held chord moves it to its new pitch").c_str(),
           mid[0] > 0.02f && mid[1] < 0.2f * mid[0] && raised[1] > 3.0f * raised[0] && raised[1] > 0.4f * mid[0]);
      TEST((std::string(synth.type) + ": the chord's other notes stay where they are").c_str(),
           low[0] > 0.02f && high[0] > 0.02f && low[1] > 0.6f * low[0] && high[1] > 0.6f * high[0]);
   }

   {
      Rig rig;
      sineRig(rig);
      rig.on(1, 60);
      rig.on(2, 60);
      rig.express(1, bent(12.0f));
      rig.render(2048);
      const auto both = rig.hear(8192);
      rig.off(1, 60);
      rig.render(1024);
      const auto second = rig.hear(8192);
      rig.off(2, 60);
      rig.render(1024);
      TEST("Two fingers on one key are two voices",
           level(both, hzOf(60)) > 0.1f && level(both, hzOf(72)) > 0.1f);
      TEST("Releasing one of them leaves the other", level(second, hzOf(60)) > 0.1f && level(second, hzOf(72)) < 0.01f);
      TEST("Releasing both is silence", peakOf(rig.hear(1024)) == 0.0f);
   }

   {
      // A Scala tuning: the bend is in semitones from the note's tuned pitch.
      Rig rig;
      addVoice(rig, synthCases()[0]);
      GraphMusicScale& scale = rig.graph.musicScale;
      const bool parsed =
      buildTuningTable("! 5edo.scl\n!\n5 equal\n 5\n!\n 240.\n 480.\n 720.\n 960.\n 2/1\n", "", scale.noteFrequency).ok;
      scale.customTuning = true;
      rig.prepare();
      const float tuned = noteFrequency(scale.noteFrequency.data(), 63);
      rig.on(1, 63, bent(1.0f));
      rig.render(1024);
      const auto heard = rig.hear(16384);
      TEST("A bend is in semitones from the tuned pitch, not in scale steps",
           parsed && std::fabs(tuned / hzOf(63) - 1.0f) > 0.01f &&
           level(heard, tuned * std::exp2(1.0f / 12.0f)) > 0.2f && level(heard, tuned) < 0.02f);
   }

   {
      Rig plain;
      sineRig(plain);
      plain.on(0, 60);
      plain.express(0, bent(5.0f));
      Rig reference;
      sineRig(reference);
      reference.on(0, 60);
      TEST("Expression without a gesture is refused and changes nothing",
           maxDifference(plain.hear(4096), reference.hear(4096)) == 0.0f &&
           plain.engine.stats().expressionsDropped == 1 && plain.engine.stats().expressionsApplied == 0);
      Rig resting;
      sineRig(resting);
      resting.on(9, 60);
      TEST("A gesture at rest sounds as a plain note", maxDifference(resting.hear(4096), reference.out) < 1e-6f);
   }

   {
      // Same events, same frames, at any host block size.
      std::vector<std::vector<float>> renders;
      uint64_t splits = 0;
      for (int block : { 128, 512, 1024 })
      {
         Rig rig(block);
         sineRig(rig);
         // Each rig has rendered one block of its own size: line them up on 2048 frames.
         rig.render(2048 - block);
         const double start = rig.now();
         rig.out.clear();
         rig.on(1, 60, {}, start + 200.0 / kRate);
         for (int i = 0; i < 40; ++i)
            rig.express(1, bent(0.05f * static_cast<float>(i)), start + (300.0 + 97.0 * i) / kRate);
         rig.render(8192);
         renders.push_back(rig.out);
         splits += rig.engine.stats().splitBlocks;
      }
      TEST("Timed expression lands on the same frames at 128, 512 and 1024-frame blocks",
           peakOf(renders[0]) > 0.1f && maxDifference(renders[0], renders[1]) == 0.0f &&
           maxDifference(renders[0], renders[2]) == 0.0f);
      TEST("Expression never splits a block (only the note-on did)", splits == 3);
   }

   {
      // The gesture's values may overtake its own timed note-on.
      Rig rig;
      sineRig(rig);
      rig.on(1, 60, {}, rig.now(2000));
      rig.express(1, bent(12.0f));
      rig.render(4096);
      const auto heard = rig.hear(8192);
      TEST("Expression waits for its gesture's note-on", level(heard, hzOf(72)) > 0.1f && level(heard, hzOf(60)) < 0.01f);
   }

   {
      Rig rig;
      sineRig(rig);
      for (int i = 0; i < 2000; ++i)
         rig.express(1, bent(0.001f * static_cast<float>(i)));
      rig.on(1, 60);
      rig.express(1, bent(12.0f));
      const bool noted = rig.engine.noteDropCount() == 0;
      rig.render(1024);
      TEST("A flood of expression never costs a note", noted && peakOf(rig.hear(1024)) > 0.1f);
      TEST("...and what it cost is counted", rig.engine.stats().expressionsDropped > 1500);
   }

   {
      // Smoothing: a jump glides, so the waveform has no step beyond the sine's own slope.
      Rig rig;
      addVoice(rig, synthCases()[0], { { "pressureTarget", 1.0f } });
      rig.prepare();
      rig.on(1, 48, pressed(1.0f));
      rig.render(2048);
      rig.express(1, pressed(0.0f));
      const auto heard = rig.hear(2048);
      float step = 0.0f;
      for (size_t i = 1; i < heard.size(); ++i)
         step = std::max(step, std::fabs(heard[i] - heard[i - 1]));
      TEST("A jump in pressure is smoothed into a fade", step < 0.01f && peakOf({ heard.end() - 512, heard.end() }) < 1e-4f);
   }
}

void test_note_expression_stopped()
{
   printf("\n=== Per-Note Expression: Stopped Transport ===\n");
   {
      Rig rig;
      sineRig(rig);
      rig.graph.transportPlaying = false;
      rig.render(512);
      rig.on(1, 60);
      rig.express(1, bent(12.0f));
      rig.render(512);
      rig.on(2, 64);
      rig.off(2, 64);
      rig.render(512);
      rig.graph.transportPlaying = true;
      rig.render(2048);
      const auto heard = rig.hear(8192);
      TEST("A finger held through Play starts at its latest expression",
           level(heard, hzOf(72)) > 0.1f && level(heard, hzOf(60)) < 0.01f);
      TEST("A tap while stopped does not sound on Play", level(heard, hzOf(64)) < 0.01f);
   }
   {
      Rig rig;
      sineRig(rig);
      rig.on(1, 60);
      rig.on(2, 60);
      rig.render(1024);
      rig.graph.transportPlaying = false;
      rig.render(512);
      rig.off(1, 60);
      rig.off(2, 60);
      rig.render(512);
      rig.graph.transportPlaying = true;
      rig.render(1024);
      TEST("Two fingers on one key, both lifted while stopped, leave no hanging voice", peakOf(rig.hear(1024)) == 0.0f);
   }
   {
      Rig rig;
      sineRig(rig);
      rig.on(1, 60);
      rig.render(1024);
      rig.graph.transportPlaying = false;
      rig.express(1, bent(12.0f));
      rig.render(512);
      rig.graph.transportPlaying = true;
      rig.render(2048);
      const auto heard = rig.hear(8192);
      TEST("A note held across a stop comes back at the bend it was moved to",
           level(heard, hzOf(72)) > 0.1f && level(heard, hzOf(60)) < 0.01f);
   }
   {
      // More held gestures than one block takes: the rest follow in the next blocks.
      Rig rig;
      sineRig(rig);
      rig.graph.transportPlaying = false;
      rig.render(512);
      rig.graph.transportPlaying = true;
      NoteMessage taken[16];
      rig.on(5, 60, bent(1.0f));
      rig.express(5, { 3.0f, 0.5f, 0.25f });
      rig.express(6, pressed(0.75f)); // a note that began before the stop
      rig.engine.absorbQueuedNotesWhileStopped();
      const int got = rig.engine.takeQueuedNotes(taken, 16);
      TEST("takeQueuedNotes hands over gestures with their latest expression",
           got == 2 && taken[0].noteId == 5 && taken[0].isNoteOn && !taken[0].isExpression &&
           taken[0].expression.pitchBend == 3.0f && taken[0].expression.slide == 0.25f && taken[1].noteId == 6 &&
           taken[1].isExpression && taken[1].expression.pressure == 0.75f);
      TEST("...and keeps nothing back", rig.engine.takeQueuedNotes(taken, 16) == 0);
   }
}

namespace
{
   /** One adapter driven directly: params from controls, its own runtime state. */
   struct Unit
   {
      const WasmModuleAdapter& adapter;
      std::vector<std::max_align_t> params;
      std::vector<std::max_align_t> runtime;

      explicit Unit(const char* type, const WasmControlMap& controls = {})
      : adapter(*WasmModuleAdapterRegistry::instance().find(type))
      , params(adapter.paramsSize() / sizeof(std::max_align_t) + 1)
      , runtime(adapter.runtimeStateSize() / sizeof(std::max_align_t) + 1)
      {
         adapter.fillParams(-1, controls, {}, params.data());
         adapter.initRuntimeState(runtime.data());
      }
      ~Unit() { adapter.destroyRuntimeState(runtime.data()); }

      std::vector<WasmNoteEvent> notes(const std::vector<WasmNoteEvent>& in, double beatStart = 0.0, double beatEnd = 0.05)
      {
         WasmNoteProcessBlock block;
         block.beatStart = beatStart;
         block.beatEnd = beatEnd;
         block.notes = in.empty() ? nullptr : in.data();
         block.noteCount = static_cast<int>(in.size());
         std::vector<WasmNoteEvent> out(128);
         int count = 0;
         adapter.processNotes(runtime.data(), params.data(), block, out.data(), 128, count);
         out.resize(static_cast<size_t>(count));
         return out;
      }

      /** The last sample of one modulation block of `frames`. */
      float modulation(const std::vector<WasmNoteEvent>& in, int frames = 1024)
      {
         std::vector<float> buffer(static_cast<size_t>(frames));
         float* channels[1] = { buffer.data() };
         WasmAudioProcessContext context;
         context.sampleRate = kRate;
         context.numSamples = frames;
         context.notes = in.empty() ? nullptr : in.data();
         context.noteCount = static_cast<int>(in.size());
         adapter.processAudio(runtime.data(), params.data(), channels, context);
         return buffer.back();
      }
   };

   WasmNoteEvent gestureOn(int noteId, int pitch, const NoteExpression& expression = {})
   {
      WasmNoteEvent e;
      e.pitch = pitch;
      e.velocity = 0.8f;
      e.isNoteOn = true;
      e.noteId = noteId;
      e.expression = expression;
      return e;
   }

   WasmNoteEvent gestureOff(int noteId, int pitch)
   {
      WasmNoteEvent e;
      e.pitch = pitch;
      e.noteId = noteId;
      return e;
   }

   WasmNoteEvent gestureMove(int noteId, const NoteExpression& expression)
   {
      WasmNoteEvent e;
      e.kind = NoteEventKind::Expression;
      e.noteId = noteId;
      e.expression = expression;
      return e;
   }

   std::vector<WasmNoteEvent> only(const std::vector<WasmNoteEvent>& events, bool on)
   {
      std::vector<WasmNoteEvent> out;
      for (const auto& e : events)
      {
         if (isNoteEvent(e) && e.isNoteOn == on)
            out.push_back(e);
      }
      return out;
   }

   bool allFrom(const std::vector<WasmNoteEvent>& events, size_t count, int noteId)
   {
      return events.size() == count && std::all_of(events.begin(), events.end(), [&](const WasmNoteEvent& e)
                                                   {
                                                      return e.noteId == noteId;
                                                   });
   }
}

void test_note_expression_processors()
{
   printf("\n=== Per-Note Expression: Note Processors ===\n");
   struct Case
   {
      const char* type;
      WasmControlMap controls;
      size_t notes; // what one key becomes
   };
   const Case cases[] = {
      { "chorder", { { "chord", 1.0f }, { "tone2", 4.0f }, { "tone3", 7.0f }, { "tone4", 0.0f } }, 3 },
      { "notefilter", { { "low", 0.0f }, { "high", 127.0f } }, 1 },
      { "noterouter", {}, 1 },
      { "capo", { { "capo", 3.0f } }, 1 },
      { "notechance", { { "chance", 1.0f } }, 1 },
      { "pitchbender", {}, 1 },
   };
   for (const Case& c : cases)
   {
      Unit unit(c.type, c.controls);
      const auto started = unit.notes({ gestureOn(5, 60, { 0.5f, 0.25f, 0.75f }) });
      const auto moved = unit.notes({ gestureMove(5, { -1.0f, 0.9f, 0.1f }) });
      const auto ended = unit.notes({ gestureOff(5, 60) });
      const auto ons = only(started, true);
      const auto offs = only(ended, false);
      const bool startOk = allFrom(ons, c.notes, 5) && ons[0].expression == NoteExpression{ 0.5f, 0.25f, 0.75f };
      const bool moveOk = moved.size() == 1 && isExpressionEvent(moved[0]) && moved[0].noteId == 5 &&
                          moved[0].expression == NoteExpression{ -1.0f, 0.9f, 0.1f };
      if (!startOk || !moveOk || !allFrom(offs, c.notes, 5))
         printf("  %s: %zu note-ons, %zu moves, %zu note-offs\n", c.type, ons.size(), moved.size(), offs.size());
      TEST((std::string(c.type) + " gives its notes the played key's id and expression").c_str(), startOk);
      TEST((std::string(c.type) + " passes new expression on").c_str(), moveOk);
      TEST((std::string(c.type) + " releases them under the same id").c_str(), allFrom(offs, c.notes, 5));
   }

   {
      Unit filter("notefilter", { { "low", 60.0f }, { "high", 72.0f } });
      TEST("A note the filter blocks gets no note from its expression",
           only(filter.notes({ gestureOn(5, 40), gestureMove(5, bent(1.0f)) }), true).empty());
   }
   {
      // Steps at an eighth: each is played by the key it comes from, at that key's expression now.
      Unit arp("arpeggiator", { { "rate", 2.0f }, { "mode", 0.0f }, { "octaves", 1.0f }, { "gate", 0.5f } });
      std::vector<WasmNoteEvent> played;
      auto run = [&](const std::vector<WasmNoteEvent>& in, double from, double to)
      {
         const auto out = arp.notes(in, from, to);
         const auto ons = only(out, true);
         played.insert(played.end(), ons.begin(), ons.end());
         return out;
      };
      run({ gestureOn(1, 60, pressed(0.2f)), gestureOn(2, 64, pressed(0.4f)) }, 0.0, 0.1);
      const auto moved = run({ gestureMove(1, pressed(0.9f)) }, 0.1, 0.2);
      for (int i = 2; i < 40; ++i)
         run({}, 0.1 * i, 0.1 * (i + 1));
      bool ids = played.size() >= 4;
      bool latest = true;
      for (size_t i = 0; i < played.size(); ++i)
      {
         ids = ids && played[i].noteId == (played[i].pitch == 60 ? 1 : 2);
         if (i >= 2)
            latest = latest && played[i].expression.pressure == (played[i].pitch == 60 ? 0.9f : 0.4f);
      }
      TEST("Arpeggiator steps carry the id of the key they come from", ids);
      TEST("...and start at that key's latest expression", latest);
      TEST("Expression reaches the step that is sounding",
           std::any_of(moved.begin(), moved.end(), isExpressionEvent));
      const auto released = arp.notes({ gestureOff(1, 60), gestureOff(2, 64) }, 4.0, 4.6);
      TEST("The arpeggiator stops with the last gesture", only(released, true).empty());
   }

   {
      // In a patch: bending one key moves its whole chord and no other key's.
      Rig rig;
      rig.add(3, "chorder", { { "chord", static_cast<float>(kChorderCustomPreset) }, { "tone2", 7.0f }, { "tone3", 0.0f }, { "tone4", 0.0f }, { "level", 1.0f } });
      addVoice(rig, synthCases()[0]);
      rig.cable(3, 0, 1, 0, PortType::Note);
      rig.prepare();
      rig.on(1, 60);
      rig.on(2, 76);
      rig.render(1024);
      const auto before = rig.hear(8192);
      rig.express(1, bent(2.0f));
      rig.render(2048);
      const auto after = rig.hear(8192);
      TEST("Through a chorder, a bend moves every tone of its own key",
           level(before, hzOf(60)) > 0.1f && level(before, hzOf(67)) > 0.1f && level(after, hzOf(60)) < 0.01f &&
           level(after, hzOf(67)) < 0.01f && level(after, hzOf(62)) > 0.1f && level(after, hzOf(69)) > 0.1f);
      TEST("...and leaves the other key's chord alone",
           level(after, hzOf(76)) > 0.1f && level(after, hzOf(83)) > 0.1f && level(after, hzOf(78)) < 0.01f);
   }
}

void test_note_expression_targets()
{
   printf("\n=== Per-Note Expression: Sound ===\n");
   adoptTestSamples();
   for (const SynthCase& synth : synthCases())
   {
      const std::string name = synth.type;
      auto play = [&](const WasmControlMap& more, int noteId, const NoteExpression& expression, int pitch = 60)
      {
         Rig rig;
         addVoice(rig, synth, more);
         rig.prepare();
         rig.on(noteId, pitch, expression);
         rig.render(2048);
         return rig.hear(8192);
      };
      const WasmControlMap byPressure = { { "pressureTarget", 1.0f }, { "pressureAmount", 1.0f } };
      const float full = buffer_rms(play(byPressure, 1, pressed(1.0f)));
      const float half = buffer_rms(play(byPressure, 1, pressed(0.5f)));
      const float none = buffer_rms(play(byPressure, 1, pressed(0.0f)));
      const float untouched = buffer_rms(play({}, 1, pressed(0.0f)));
      const float plain = buffer_rms(play(byPressure, 0, {}));
      printf("  %-13s volume by pressure: %.4f / %.4f / %.4f, off %.4f, plain note %.4f\n", synth.type, none, half, full,
             untouched, plain);
      TEST((name + ": pressure drives volume").c_str(),
           full > 0.01f && none < 1e-5f && half > 0.4f * full && half < 0.6f * full);
      TEST((name + ": a target that is off, or a plain note, plays at full level").c_str(),
           std::fabs(untouched - full) < 0.02f * full && std::fabs(plain - full) < 0.02f * full);

      const WasmControlMap bySlide = { { "slideTarget", 2.0f }, { "slideAmount", 1.0f } };
      // At the note's pitch: the string also rings at the exciter's, which is below any cutoff here.
      const float open = meanLevel(play(bySlide, 1, slid(1.0f), 84), 84);
      const float shut = meanLevel(play(bySlide, 1, slid(0.0f), 84), 84);
      printf("  %-13s cutoff by slide:    %.4f / %.4f\n", synth.type, shut, open);
      TEST((name + ": slide drives a lowpass").c_str(), open > 0.001f && shut < 0.1f * open);
   }
   {
      Rig rest;
      Rig pushed;
      for (Rig* rig : { &rest, &pushed })
      {
         addVoice(*rig, synthCases()[1], { { "pressureTarget", 3.0f } });
         rig->prepare();
         rig->on(1, 48, pressed(rig == &pushed ? 1.0f : 0.0f));
         rig->render(2048);
      }
      const float dull = brightness(rest.hear(8192));
      const float bright = brightness(pushed.hear(8192));
      printf("  fmsynth       FM index by pressure: brightness %.4f / %.4f\n", dull, bright);
      TEST("fmsynth: pressure drives the FM index", bright > 2.0f * dull);
   }
   {
      SynthCase grains = synthCases()[4];
      grains.extras["sampleHash"] = kHalvesHash;
      Rig start;
      Rig moved;
      for (Rig* rig : { &start, &moved })
      {
         addVoice(*rig, grains, { { "pos", 0.2f }, { "slideTarget", 3.0f }, { "slideAmount", 0.6f } });
         rig->prepare();
         rig->on(1, 60, slid(rig == &moved ? 1.0f : 0.0f));
         rig->render(16384);
      }
      const auto first = start.hear(8 * static_cast<int>(kWindow));
      const auto second = moved.hear(8 * static_cast<int>(kWindow));
      TEST("seaofgrain: slide drives the grain position",
           meanLevel(first, 60) > 5.0f * meanLevel(first, 84) && meanLevel(second, 84) > 5.0f * meanLevel(second, 60));
   }
}

void test_expression_modulators()
{
   printf("\n=== pressuretocv / slidetocv ===\n");
   auto near = [](float a, float b)
   {
      return std::fabs(a - b) < 1e-5f;
   };
   {
      Unit cv("pressuretocv", { { "min", 0.0f }, { "max", 1.0f } });
      TEST("Pressure of the note, once pressed", near(cv.modulation({ gestureOn(1, 60, pressed(0.25f)) }), 0.25f));
      TEST("It follows the finger", near(cv.modulation({ gestureMove(1, pressed(0.75f)) }), 0.75f));
      TEST("The newest note wins", near(cv.modulation({ gestureOn(2, 64, pressed(0.1f)) }), 0.1f) &&
                                   near(cv.modulation({ gestureMove(1, pressed(0.9f)) }), 0.1f));
      TEST("Releasing it hands back to the one still held", near(cv.modulation({ gestureOff(2, 64) }), 0.9f));
      TEST("The last note leaves its value", near(cv.modulation({ gestureOff(1, 60) }), 0.9f) &&
                                             near(cv.modulation({}), 0.9f));
      TEST("A note without expression reads half", near(cv.modulation({ gestureOn(0, 60) }), 0.5f));
      const float glide = Unit("pressuretocv").modulation({ gestureOn(1, 60, pressed(0.2f)) }, 64);
      TEST("The first note starts on its value", near(glide, 0.2f));
   }
   {
      Unit cv("slidetocv", { { "min", 1.0f }, { "max", 0.0f } });
      TEST("slidetocv maps the slide onto min..max, inverted here",
           near(cv.modulation({ gestureOn(1, 60, slid(0.75f)) }), 0.25f) && near(cv.modulation({ gestureOn(0, 62) }), 1.0f));
   }
   {
      // "Pen pressure on the on-screen keyboard opens a filter", in a patch.
      Rig rig;
      rig.add(1, "oscillator", { { "volume", 0.3f }, { "waveform", 1.0f } })
      .add(2, "filter", { { "cutoff", 200.0f }, { "resonance", 0.1f } })
      .add(3, "output", { { "dcblock", 0.0f } })
      .add(4, "pressuretocv")
      .cable(1, 0, 2, 0, PortType::Audio)
      .cable(4, 0, 2, 1, PortType::Modulation)
      .cable(2, 0, 3, 0, PortType::Audio);
      rig.prepare();
      rig.on(1, 45, pressed(0.0f));
      rig.render(4096);
      const float light = level(rig.hear(8192), 8.0f * hzOf(45));
      rig.express(1, pressed(1.0f));
      rig.render(4096);
      const float hard = level(rig.hear(8192), 8.0f * hzOf(45));
      printf("  filter by pressure: eighth harmonic %.5f -> %.5f\n", light, hard);
      TEST("Pressure opens a filter through pressuretocv, played with no Note cable", hard > 5.0f * light && hard > 0.001f);
   }
   {
      ModuleCanvas canvas;
      ModuleCanvas::StateSnapshot ignored;
      const int press = canvas.createModule("pressuretocv", 0, 0);
      const int slide = canvas.createModule("slidetocv", 200, 0);
      Module* ui = canvas.getModule(press);
      TEST("Both modulators have a panel with Min and Max", ui && canvas.getModule(slide) && ui->getControlValue("max") == 1.0f &&
                                                            ui->getControlValue("min") == 0.0f);
   }
}

void test_expression_is_not_patch_data()
{
   printf("\n=== Per-Note Expression: Patch, Panels, Undo ===\n");
   ModuleCanvas canvas;
   const int osc = canvas.createModule("oscillator", 100, 300);
   const int sampler = canvas.createModule("sampler", 500, 300);
   const int out = canvas.createModule("output", 900, 300);
   canvas.connectModules(osc, 0, out, 0);
   canvas.setTransportPlaying(true);
   canvas.setModuleControlValue(osc, "pressureTarget", 2.0f);
   canvas.setModuleControlValue(osc, "pressureAmount", 0.4f);

   const std::string before = serializePatchState(canvas.createStateSnapshot(), 0);
   const int undoBefore = canvas.undoDepth();
   const auto graph = canvas.getAudioGraphSnapshot();
   AudioGraphEngine engine;
   engine.prepareForBlock(512, 128, 32);
   engine.prepareRuntimeStates(*graph);
   std::vector<float> l(512), r(512);
   float* channels[2] = { l.data(), r.data() };
   engine.processBlock(*graph, channels, 2, 512, kRate);
   NoteMessage note;
   note.noteId = 1;
   note.isNoteOn = true;
   note.velocity = 1.0f;
   note.expression = { 7.5f, 0.625f, 0.375f };
   engine.queueNote(note);
   note.isExpression = true;
   note.expression = { -3.25f, 0.875f, 0.125f };
   engine.queueNote(note);
   engine.processBlock(*graph, channels, 2, 512, kRate);
   const std::string after = serializePatchState(canvas.createStateSnapshot(), 0);
   TEST("Playing with expression leaves the patch and the undo stack as they were",
        engine.stats().expressionsApplied == 1 && peakOf(l) > 0.0f && before == after && canvas.undoDepth() == undoBefore);
   TEST("What the patch saves is where the expression goes",
        after.find("pressureTarget") != std::string::npos && after.find("pitchBend") == std::string::npos &&
        after.find("noteId") == std::string::npos);

   ModuleCanvas::StateSnapshot loaded;
   int viewMode = 0;
   std::string error;
   ModuleCanvas restored;
   const bool applied = deserializePatchState(after, loaded, viewMode, error) && restored.applyStateSnapshot(loaded);
   Module* restoredOsc = restored.getModule(osc);
   TEST("Targets and amounts survive a save and load",
        applied && restoredOsc && restoredOsc->getControlValue("pressureTarget") == 2.0f &&
        std::fabs(restoredOsc->getControlValue("pressureAmount") - 0.4f) < 1e-6f &&
        restoredOsc->getControlValue("slideTarget") == 0.0f);

   // The rows on the synth panels.
   for (int id : { osc, sampler })
   {
      Module* module = canvas.getModule(id);
      canvas.setModuleControlValue(id, "pressureTarget", 0.0f);
      canvas.setModuleControlValue(id, "pressureAmount", 1.0f);
      const std::string name = id == osc ? "oscillator" : "sampler";
      float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
      const bool hasTarget = module->controlRect("pressureTarget", rx, ry, rw, rh);
      TEST((name + ": the pressure row is on the panel").c_str(),
           hasTarget && module->controlNameAt(rx + rw * 0.5f, ry + rh * 0.5f) == "pressureTarget");
      if (!hasTarget)
         continue;
      // The canvas view is offset by 40 under the header at scale 1.
      const int depth = canvas.undoDepth();
      const float amountBefore = module->getControlValue("pressureAmount");
      canvas.onMouseDown(rx + rw * 0.5f, ry + rh * 0.5f + 40.0f, 0);
      canvas.onMouseUp(rx + rw * 0.5f, ry + rh * 0.5f + 40.0f, 0);
      TEST((name + ": a click picks its target").c_str(), module->getControlValue("pressureTarget") == 1.0f);
      TEST((name + ": ...as one undo step").c_str(), canvas.undoDepth() == depth + 1);
      // The amount row appears with a target.
      const bool hasAmount = module->controlRect("pressureAmount", rx, ry, rw, rh);
      TEST((name + ": ...and shows the amount").c_str(), hasAmount);
      if (!hasAmount)
         continue;
      const float y = ry + rh * 0.5f + 40.0f;
      canvas.onMouseDown(rx + rw * 0.9f, y, 0);
      canvas.onMouseMove(rx + rw * 0.5f, y, rx + rw * 0.9f, y);
      canvas.onMouseUp(rx + rw * 0.5f, y, 0);
      const float amount = module->getControlValue("pressureAmount");
      TEST((name + ": a drag sets the amount and keeps the target").c_str(),
           amount > 0.3f && amount < 0.7f && module->getControlValue("pressureTarget") == 1.0f);
      canvas.undo();
      canvas.undo();
      TEST((name + ": undo takes both back").c_str(),
           module->getControlValue("pressureTarget") == 0.0f && module->getControlValue("pressureAmount") == amountBefore);
      canvas.setModuleControlValue(id, "slideTarget", 9.0f);
      TEST((name + ": an out-of-range target is clamped").c_str(), module->getControlValue("slideTarget") == 2.0f);
   }
}

namespace
{
   int floatBits(float value)
   {
      int bits = 0;
      std::memcpy(&bits, &value, sizeof(bits));
      return bits;
   }

   /** The records AudioRemote.cpp puts in the event ring for `note`. */
   std::vector<int> eventRecords(const NoteMessage& note, int64_t frame)
   {
      const int low = static_cast<int>(static_cast<uint32_t>(frame));
      auto expression = [&](int32_t flags, int startFrame)
      {
         return std::vector<int>{ audioEngineNoteHead(AudioEngineEventType::Expression, note.noteId, flags),
                                  floatBits(note.expression.pitchBend),
                                  static_cast<int>(packPressureSlide(note.expression)), startFrame };
      };
      if (note.isExpression)
         return expression(kAudioEngineExpressionTimed, low);
      std::vector<int> words;
      if (note.isNoteOn && note.noteId != 0)
         words = expression(kAudioEngineExpressionPrelude, 0);
      const std::vector<int> record = { audioEngineNoteHead(AudioEngineEventType::Note, note.noteId),
                                        note.pitch | (note.channel << 8) | ((note.isNoteOn ? 1 : 0) << 12) | kAudioEngineNoteTimed,
                                        floatBits(note.velocity), low };
      words.insert(words.end(), record.begin(), record.end());
      return words;
   }
}

void test_note_expression_midi_out()
{
   printf("\n=== Per-Note Expression: MIDI Out ===\n");
   Rig rig;
   rig.add(3, "chorder", { { "chord", static_cast<float>(kChorderCustomPreset) }, { "tone2", 7.0f }, { "tone3", 0.0f }, { "tone4", 0.0f } });
   addVoice(rig, synthCases()[0]);
   rig.cable(3, 0, 1, 0, PortType::Note);
   rig.prepare();
   rig.engine.setMidiOutCapture(true);
   auto drain = [&]()
   {
      std::vector<AudioGraphEngine::MidiOutNote> notes(64);
      notes.resize(static_cast<size_t>(rig.engine.drainMidiOut(notes.data(), 64)));
      return notes;
   };
   rig.on(1, 60, pressed(0.5f));
   rig.render(512);
   const auto started = drain();
   TEST("A gesture's chord goes out with its id and expression",
        started.size() == 2 && started[0].noteId == 1 && started[1].noteId == 1 && started[1].expression.pressure == 0.5f);
   rig.express(1, { 1.5f, 0.25f, 1.0f });
   rig.render(512);
   const auto moved = drain();
   TEST("New expression goes out once, for the gesture",
        moved.size() == 1 && moved[0].isExpression && moved[0].noteId == 1 && moved[0].expression.pitchBend == 1.5f);

   int words[kMidiOutWords];
   packMidiOutNote(moved[0], words);
   float bend = 0.0f;
   std::memcpy(&bend, &words[2], sizeof(bend));
   const NoteExpression unpacked = unpackExpression(bend, static_cast<uint32_t>(words[3]));
   TEST("The wire record carries it", ((words[0] >> 21) & 1) == 1 && words[1] == 1 && unpacked.pitchBend == 1.5f &&
                                      std::fabs(unpacked.pressure - 0.25f) < 1e-4f && unpacked.slide == 1.0f);

   rig.graph.transportPlaying = false;
   rig.render(512);
   const auto stopped = drain();
   TEST("Stop releases every note of the gesture on the port",
        stopped.size() == 2 && !stopped[0].isNoteOn && stopped[0].noteId == 1 && stopped[1].noteId == 1 &&
        stopped[0].pitch != stopped[1].pitch);

   Rig keys;
   addVoice(keys, synthCases()[0]);
   keys.add(3, "notefilter", { { "low", 0.0f }, { "high", 127.0f } }).cable(3, 0, 1, 0, PortType::Note);
   keys.prepare();
   keys.engine.setMidiOutCapture(true);
   auto count = [&](bool on)
   {
      AudioGraphEngine::MidiOutNote notes[64];
      const int got = keys.engine.drainMidiOut(notes, 64);
      return static_cast<int>(std::count_if(notes, notes + got, [on](const AudioGraphEngine::MidiOutNote& n)
                                            {
                                               return n.isNoteOn == on;
                                            }));
   };
   for (int id = 1; id <= 20; ++id)
      keys.on(id, 40 + id);
   keys.render(512);
   const int started20 = count(true);
   keys.graph.transportPlaying = false;
   keys.render(512);
   TEST("Twenty gestures, twenty note-offs at Stop", started20 == 20 && count(false) == 20);
}

/** Interleaved stereo of `graph` played by `performance`, with the worklet engine's records and codec. */
std::vector<float> renderWorkletPerformance(const AudioGraphSnapshot& graph, const std::vector<NoteMessage>& performance, int frames)
{
   constexpr int kQuantum = 128;
   std::vector<uint8_t> wire;
   encodeAudioGraphSnapshot(graph, wire);
   std::vector<float> out;
   if (bespoke_audio_init(static_cast<int>(kRate), 2048) != 0 ||
       bespoke_audio_apply_snapshot(wire.data(), static_cast<int>(wire.size()), 1) != 0)
      return out;
   std::vector<float> left(kQuantum), right(kQuantum);
   size_t played = 0;
   for (int written = 0; written < frames; written += kQuantum)
   {
      while (played < performance.size() && performance[played].timestamp * kRate < written + kQuantum)
      {
         const NoteMessage& note = performance[played++];
         const auto words = eventRecords(note, std::llround(note.timestamp * static_cast<double>(kRate)));
         bespoke_audio_apply_events(words.data(), static_cast<int>(words.size()) / kAudioEngineEventWords);
      }
      bespoke_audio_process(left.data(), right.data(), kQuantum, static_cast<double>(written));
      for (int i = 0; i < kQuantum && written + i < frames; ++i)
      {
         out.push_back(left[static_cast<size_t>(i)]);
         out.push_back(right[static_cast<size_t>(i)]);
      }
   }
   return out;
}

namespace
{
   std::vector<float> renderLivePerformance(const AudioGraphSnapshot& graph, const std::vector<NoteMessage>& performance,
                                            int blockSize, int frames)
   {
      AudioGraphEngine engine;
      engine.prepareForBlock(blockSize, std::max(8, graph.processPlan.bufferSlotCount + 4),
                             std::max(4, graph.processPlan.modulationSlotCount + 2));
      engine.prepareRuntimeStates(graph);
      std::vector<float> left(static_cast<size_t>(blockSize)), right(static_cast<size_t>(blockSize));
      float* channels[2] = { left.data(), right.data() };
      std::vector<float> out;
      size_t played = 0;
      for (int written = 0; written < frames;)
      {
         const int n = std::min(blockSize, frames - written);
         while (played < performance.size() && performance[played].timestamp * kRate < written + n)
            engine.queueNote(performance[played++]);
         gAudioCallbackActive.store(true, std::memory_order_release);
         engine.processBlock(graph, channels, 2, n, kRate, static_cast<double>(written) / kRate);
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
}

void test_recorded_gesture()
{
   printf("\n=== Recorded MPE Gesture: Live, Worklet, Offline ===\n");
   std::vector<NoteMessage> performance;
   TEST("The recorded gesture loads", loadPerformance("/golden/mpe-gesture.notes", performance) && performance.size() > 300);
   std::ifstream in("/golden/mpe-gesture.json", std::ios::binary);
   std::stringstream text;
   text << in.rdbuf();
   ModuleCanvas::StateSnapshot loaded;
   int viewMode = 0;
   std::string error;
   ModuleCanvas canvas;
   const bool applied = deserializePatchState(text.str(), loaded, viewMode, error) && canvas.applyStateSnapshot(loaded) &&
                        canvas.placeholderCount() == 0;
   TEST("Its patch loads", applied);
   if (!applied)
      return;
   canvas.setTransportPlaying(true);
   const auto graph = canvas.getAudioGraphSnapshot();

   constexpr double kSeconds = 0.75;
   constexpr int kFrames = static_cast<int>(kRate * kSeconds);
   std::vector<float> offline;
   renderGraphOfflinePcm(*graph, kSeconds, static_cast<int>(kRate), offline, error, performance);
   TEST("Offline render of the gesture is audible", peakOf(offline) > 0.05f);
   for (int block : { 128, 512, 1024 })
   {
      const float diff = maxDifference(offline, renderLivePerformance(*graph, performance, block, kFrames));
      printf("  live at %4d-frame blocks vs offline: max difference %g\n", block, diff);
      TEST(("Live at " + std::to_string(block) + "-frame blocks matches the offline render").c_str(), diff == 0.0f);
   }
   // Pressure and slide cross the event ring as 16-bit fractions.
   const float worklet = maxDifference(offline, renderWorkletPerformance(*graph, performance, kFrames));
   printf("  worklet engine vs offline: max difference %g\n", worklet);
   TEST("The worklet engine matches the offline render", worklet < 1e-4f);

   std::vector<NoteMessage> still = performance;
   std::erase_if(still, [](const NoteMessage& n)
                 {
                    return n.isExpression;
                 });
   std::vector<float> flat;
   renderGraphOfflinePcm(*graph, kSeconds, static_cast<int>(kRate), flat, error, still);
   TEST("Without its expression the gesture sounds different", maxDifference(offline, flat) > 0.05f);
}

void test_expression_cpu_budget()
{
   printf("\n=== Per-Note Expression: CPU Budget ===\n");
   // Every expressive synth with all its voices moving on every control period, both targets on.
   Rig rig(128);
   adoptTestSamples();
   int id = 10;
   rig.add(1, "output").add(2, "pressuretocv").add(3, "slidetocv");
   int voices = 0;
   for (const SynthCase& synth : synthCases())
   {
      rig.add(id, synth.type, with(synth.controls, { { "pressureTarget", 2.0f }, { "slideTarget", 1.0f }, { "volume", 0.1f } }), synth.extras)
      .cable(id, 0, 1, 0, PortType::Audio);
      ++id;
      ++voices;
   }
   rig.prepare();
   for (int finger = 1; finger <= 10; ++finger)
      rig.on(finger, 45 + finger * 3);
   std::vector<double> times;
   for (int b = 0; b < 1100; ++b)
   {
      for (int finger = 1; finger <= 10; ++finger)
      {
         const float t = 0.02f * static_cast<float>(b) + static_cast<float>(finger);
         rig.express(finger, { std::sin(t), 0.5f + 0.5f * std::sin(t * 1.3f), 0.5f + 0.5f * std::cos(t) });
      }
      const auto start = std::chrono::steady_clock::now();
      rig.render(128);
      if (b >= 100)
         times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
   }
   std::sort(times.begin(), times.end());
   const double periodMs = 1000.0 * 128.0 / kRate;
   const double p50 = times[times.size() / 2];
   const double p99 = times[times.size() * 99 / 100];
   printf("  %d synths, ten fingers: p50 %.3f ms, p99 %.3f ms (period %.3f ms, p99 %.0f%%)\n", voices, p50, p99, periodMs,
          100.0 * p99 / periodMs);
   printf(
   "BESPOKE_PERF_JSON {\"bench\":\"engine_expression_block\",\"blockFrames\":128,\"sampleRate\":%d,"
   "\"periodMs\":%.4f,\"p50Ms\":%.4f,\"p99Ms\":%.4f,\"p99PeriodPercent\":%.2f,\"budgetPeriodPercent\":50}\n",
   static_cast<int>(kRate), periodMs, p50, p99, 100.0 * p99 / periodMs);
   TEST("Every value was applied: ten per block", rig.engine.stats().expressionsApplied == 11000);
#if defined(BESPOKE_WASM_INSTRUMENTED_TESTS)
   printf("  (timing threshold skipped for the instrumented build)\n");
#else
   TEST("Ten moving fingers on five synths p99 under half the block period", p99 < periodMs * 0.5);
#endif
}
