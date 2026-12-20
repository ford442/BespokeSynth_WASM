// Sound quality (#148): the oscillator's PolyBLEP saw and square, and 2x / 4x oversampling for the
// waveshaper, distortion and FM synth. Aliasing is measured as the share of energy away from the
// harmonics of the fundamental; oversampling's latency is checked against what the plan reports.
#include "test_common.h"
#include "Oscillator.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include "BespokeWasm/dsp/Fft.h"
#include "BespokeWasm/dsp/Oversampler.h"

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr double kTwoPi = 6.283185307179586;

   /**
    * Energy more than 6 bins from any multiple of f0, relative to all energy, in dB (Blackman-
    * Harris window, 8192 points from `start`). Aliases of a pitch that does not divide the sample
    * rate land between the harmonics, so a lower value means less aliasing.
    */
   float inharmonicDb(const std::vector<float>& x, size_t start, float f0, float rate)
   {
      constexpr int kSize = 8192;
      dsp::RealFft fft(kSize);
      float* time = fft.timeBuffer();
      for (int i = 0; i < kSize; ++i)
      {
         const double p = kTwoPi * i / kSize;
         const double w = 0.35875 - 0.48829 * std::cos(p) + 0.14128 * std::cos(2 * p) - 0.01168 * std::cos(3 * p);
         time[i] = static_cast<float>(x[start + static_cast<size_t>(i)] * w);
      }
      fft.forward();
      const float* spectrum = fft.spectrumBuffer();
      const double binHz = rate / kSize;
      double harmonic = 0.0, other = 0.0;
      for (int bin = 1; bin < kSize / 2; ++bin)
      {
         const double power = static_cast<double>(spectrum[2 * bin]) * spectrum[2 * bin] +
                              static_cast<double>(spectrum[2 * bin + 1]) * spectrum[2 * bin + 1];
         const double hz = bin * binHz;
         const double nearest = std::round(hz / f0) * f0; // 0: DC, which FM can have
         if (std::fabs(hz - nearest) <= 6.0 * binHz)
            harmonic += power;
         else
            other += power;
      }
      return static_cast<float>(10.0 * std::log10(std::max(1e-30, other / std::max(1e-30, harmonic + other))));
   }

   struct Graph
   {
      AudioGraphSnapshot graph;

      Graph()
      {
         graph.transportPlaying = true;
         graph.transportBPM = 120.0f;
      }

      void add(int id, const char* type, const WasmControlMap& controls = {}) { appendAudioGraphNode(graph, id, type, true, controls, {}); }
      void connect(int src, int dst) { graph.connections.push_back({ src, 0, dst, 0, PortType::Audio, PortType::Audio }); }

      const AudioProcessPlan& compile()
      {
         compileAudioProcessPlan(graph, graph.processPlan);
         return graph.processPlan;
      }

      std::vector<float> render(int frames, int block = 128)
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
   };

   const WasmControlMap kPlainOutput = { { "limit", 0.0f }, { "dcblock", 0.0f } };

   /** A free-running oscillator straight into the Output. */
   std::vector<float> oscillator(int waveform, float hz, int frames)
   {
      Graph g;
      g.add(1, "oscillator", { { "frequency", hz }, { "volume", 0.5f }, { "waveform", static_cast<float>(waveform) } });
      g.add(2, "output", kPlainOutput);
      g.connect(1, 2);
      g.compile();
      return g.render(frames);
   }

   /** The same oscillator without band limiting, as the desktop draws it. */
   std::vector<float> naiveOscillator(OscillatorType type, float hz, int frames)
   {
      Oscillator osc(type);
      std::vector<float> out(static_cast<size_t>(frames));
      float phase = 0.0f;
      const float increment = static_cast<float>(kTwoPi) * hz / kRate;
      for (int i = 0; i < frames; ++i)
      {
         out[static_cast<size_t>(i)] = 0.5f * osc.Value(phase);
         phase += increment;
         if (phase >= static_cast<float>(kTwoPi))
            phase = std::fmod(phase, static_cast<float>(kTwoPi));
      }
      return out;
   }

   void testBlepShapes()
   {
      // Sine and triangle stay the desktop's shapes exactly; saw and square differ only next to a jump.
      bool sineSame = true, triangleSame = true, sawNaiveAway = true, squareNaiveAway = true;
      Oscillator sine(kOsc_Sin), triangle(kOsc_Tri), saw(kOsc_Saw), square(kOsc_Square);
      const float dt = 0.01f;
      for (int i = 0; i < 4000; ++i)
      {
         const float phase = static_cast<float>(kTwoPi) * static_cast<float>(i) / 4000.0f;
         const float t = static_cast<float>(i) / 4000.0f;
         sineSame = sineSame && dsp::blepSample(dsp::Waveform::Sine, phase, dt) == sine.Value(phase);
         triangleSame = triangleSame && dsp::blepSample(dsp::Waveform::Triangle, phase, dt) == triangle.Value(phase);
         const bool nearWrap = t < dt * 1.01f || t > 1.0f - dt * 1.01f;
         const bool nearHalf = std::fabs(t - 0.5f) < dt * 1.01f;
         if (!nearWrap)
            sawNaiveAway = sawNaiveAway && std::fabs(dsp::blepSample(dsp::Waveform::Saw, phase, dt) - saw.Value(phase)) < 1e-6f;
         if (!nearWrap && !nearHalf)
            squareNaiveAway = squareNaiveAway && dsp::blepSample(dsp::Waveform::Square, phase, dt) == square.Value(phase);
      }
      TEST("The oscillator's sine is the desktop sine", sineSame);
      TEST("The oscillator's triangle is the desktop triangle", triangleSame);
      TEST("PolyBLEP saw is the naive saw away from its jump", sawNaiveAway);
      TEST("PolyBLEP square is the naive square away from its jumps", squareNaiveAway);

      // High saws and squares: much of what folds back below Nyquist is gone. 48000 / f0 is not
      // whole for these pitches, so aliases fall between the harmonics.
      const int frames = 16384;
      for (const float hz : { 1760.0f, 3520.0f }) // A6, A7
      {
         for (const auto& [waveform, type, name] :
              { std::tuple<int, OscillatorType, const char*>{ 1, kOsc_Saw, "saw" }, std::tuple<int, OscillatorType, const char*>{ 2, kOsc_Square, "square" } })
         {
            const float naive = inharmonicDb(naiveOscillator(type, hz, frames), 4096, hz, kRate);
            const float blep = inharmonicDb(oscillator(waveform, hz, frames), 4096, hz, kRate);
            printf("  %s at %.0f Hz: aliasing %.1f dB naive, %.1f dB PolyBLEP\n", name, hz, naive, blep);
            TEST("PolyBLEP cuts a high oscillator's aliasing by 10 dB", blep < naive - 10.0f);
         }
      }
      const std::vector<float> low = oscillator(1, 110.0f, 4800);
      float peak = 0.0f;
      for (float s : low)
         peak = std::max(peak, std::fabs(s));
      TEST("A low PolyBLEP saw keeps its level", peak > 0.45f && peak < 0.56f);
   }

   void testOversamplerLatency()
   {
      const int frames = 4000;
      std::vector<float> sine(static_cast<size_t>(frames));
      for (int i = 0; i < frames; ++i)
         sine[static_cast<size_t>(i)] = static_cast<float>(0.8 * std::sin(kTwoPi * 1000.0 * i / kRate));

      auto shiftedError = [&](const std::vector<float>& out, int shift)
      {
         float worst = 0.0f;
         for (int i = 200; i < frames; ++i)
            worst = std::max(worst, std::fabs(out[static_cast<size_t>(i)] - sine[static_cast<size_t>(i - shift)]));
         return worst;
      };
      for (int factor : { 2, 4 })
      {
         dsp::Oversampler os;
         std::vector<float> out(static_cast<size_t>(frames));
         for (int i = 0; i < frames; ++i)
            out[static_cast<size_t>(i)] = os.process(sine[static_cast<size_t>(i)], factor, [](float x)
                                                     {
                                                        return x;
                                                     });
         const int latency = dsp::Oversampler::latency(factor);
         const float error = shiftedError(out, latency);
         printf("  %dx round trip: %d samples late, error %.2e (one sample off: %.2e)\n", factor, latency, error,
                shiftedError(out, latency + 1));
         TEST("Oversampling up and down is a pure delay of latency() samples",
              error < 2e-3f && shiftedError(out, latency + 1) > 0.05f && shiftedError(out, latency - 1) > 0.05f);

         // A source rendered at the high rate: its last sample of each group falls on the host sample.
         dsp::Oversampler generator;
         int k = 0;
         std::vector<float> generated(static_cast<size_t>(frames));
         for (int i = 0; i < frames; ++i)
            generated[static_cast<size_t>(i)] = generator.generate(factor, [&]()
                                                                   {
                                                                      ++k;
                                                                      const double t = static_cast<double>(k - factor) / factor;
                                                                      return static_cast<float>(0.8 * std::sin(kTwoPi * 1000.0 * t / kRate));
                                                                   });
         const int sourceLatency = dsp::Oversampler::sourceLatency(factor);
         const float sourceError = shiftedError(generated, sourceLatency);
         printf("  %dx source: %d samples late, error %.2e\n", factor, sourceLatency, sourceError);
         TEST("A source decimated from the high rate is sourceLatency() samples late", sourceError < 2e-3f);
      }
   }

   /** Inharmonic energy of a 4.5 kHz sine through `type` with `controls` plus oversample = off / 2x / 4x. */
   std::array<float, 3> shapedAliasing(const char* type, WasmControlMap controls)
   {
      std::array<float, 3> db{};
      const float hz = 4500.0f;
      for (int setting = 0; setting < 3; ++setting)
      {
         controls["oversample"] = static_cast<float>(setting);
         Graph g;
         g.add(1, "oscillator", { { "frequency", hz }, { "volume", 0.9f } });
         g.add(2, type, controls);
         g.add(3, "output", kPlainOutput);
         g.connect(1, 2);
         g.connect(2, 3);
         g.compile();
         db[static_cast<size_t>(setting)] = inharmonicDb(g.render(16384), 4096, hz, kRate);
      }
      printf("  %s aliasing: off %.1f dB, 2x %.1f dB, 4x %.1f dB\n", type, db[0], db[1], db[2]);
      return db;
   }

   void testOversampledShaping()
   {
      const auto shaper = shapedAliasing("waveshaper", { { "drive", 6.0f }, { "mode", 1.0f }, { "mix", 1.0f }, { "level", 0.5f } });
      TEST("Waveshaper at 2x aliases at least 10 dB less", shaper[1] < shaper[0] - 10.0f);
      TEST("Waveshaper at 4x aliases less than at 2x", shaper[2] < shaper[1] - 3.0f);
      const auto distortion = shapedAliasing("distortion", { { "type", 2.0f }, { "preamp", 3.0f }, { "level", 0.5f } });
      TEST("Distortion (hard clip) at 2x aliases at least 6 dB less", distortion[1] < distortion[0] - 6.0f);
      TEST("Distortion at 4x aliases less than at 2x", distortion[2] < distortion[1] - 3.0f);

      // FM: a bright high note whose sidebands reach past Nyquist.
      const WasmModuleAdapter& fm = *WasmModuleAdapterRegistry::instance().find("fmsynth");
      std::array<float, 3> fmDb{};
      const int pitch = 96; // C7
      const float f0 = 440.0f * std::exp2((pitch - 69) / 12.0f);
      for (int setting = 0; setting < 3; ++setting)
      {
         std::vector<uint8_t> params(fm.paramsSize() + 8), runtime(fm.runtimeStateSize() + 8);
         auto align = [](std::vector<uint8_t>& bytes)
         {
            return reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(bytes.data()) + 7u) & ~uintptr_t{ 7 });
         };
         fm.fillParams(-1, { { "mod", 20.0f }, { "sustain", 1.0f }, { "modSustain", 1.0f }, { "oversample", static_cast<float>(setting) } }, {}, align(params));
         fm.initRuntimeState(align(runtime));
         std::vector<float> out;
         std::vector<float> block(512);
         WasmNoteEvent on;
         on.pitch = pitch;
         on.velocity = 1.0f;
         on.isNoteOn = true;
         for (int b = 0; b < 32; ++b)
         {
            WasmAudioProcessContext context;
            context.sampleRate = kRate;
            context.numSamples = 512;
            context.numChannels = 1;
            context.notes = b == 0 ? &on : nullptr;
            context.noteCount = b == 0 ? 1 : 0;
            context.hasNoteCable = true;
            float* channels[1] = { block.data() };
            fm.processAudio(align(runtime), align(params), channels, context);
            out.insert(out.end(), block.begin(), block.end());
         }
         fm.destroyRuntimeState(align(runtime));
         fmDb[static_cast<size_t>(setting)] = inharmonicDb(out, 4096, f0, kRate);
      }
      printf("  fmsynth aliasing: off %.1f dB, 2x %.1f dB, 4x %.1f dB\n", fmDb[0], fmDb[1], fmDb[2]);
      TEST("FM at 2x aliases at least 10 dB less", fmDb[1] < fmDb[0] - 10.0f);
      TEST("FM at 4x aliases no more than at 2x", fmDb[2] < fmDb[1] + 1.0f);
   }

   void testOversamplingLatencyInThePlan()
   {
      for (int setting = 0; setting < 3; ++setting)
      {
         const int factor = dsp::Oversampler::factorOf(setting);
         Graph g;
         g.add(1, "oscillator", { { "frequency", 220.0f }, { "volume", 0.4f }, { "waveform", 1.0f } });
         g.add(2, "waveshaper", { { "mix", 0.0f }, { "level", 1.0f }, { "oversample", static_cast<float>(setting) } });
         g.add(3, "output", kPlainOutput);
         g.connect(1, 2);
         g.connect(2, 3);
         g.connect(1, 3);
         const AudioProcessPlan& plan = g.compile();
         const int latency = dsp::Oversampler::latency(factor);
         TEST("The plan carries the waveshaper's oversampling latency", plan.outputLatency == latency && plan.compensationFrames == latency);

         // Mix 0 is the dry signal through the filters: the parallel path lines up with it.
         Graph direct;
         direct.add(1, "oscillator", { { "frequency", 220.0f }, { "volume", 0.4f }, { "waveform", 1.0f } });
         direct.add(3, "output", kPlainOutput);
         direct.connect(1, 3);
         direct.compile();
         const std::vector<float> reference = direct.render(4800);
         const std::vector<float> both = g.render(4800);
         float worst = 0.0f;
         for (size_t i = static_cast<size_t>(latency) + 64; i < both.size(); ++i)
            worst = std::max(worst, std::fabs(both[i] - 2.0f * reference[i - static_cast<size_t>(latency)]));
         printf("  waveshaper %dx beside a dry path: error %.2e\n", factor, worst);
         TEST("A dry path beside an oversampled waveshaper stays aligned", worst < 0.02f);
      }

      // The control republishes (the plan's latency depends on it) and takes no modulation cable.
      ModuleCanvas canvas;
      canvas.setParamSink([](const ParamChange&)
                          {
                             return true;
                          });
      const int osc = canvas.createModule("oscillator", 0, 0);
      const int shaper = canvas.createModule("waveshaper", 200, 0);
      const int lfo = canvas.createModule("lfo", 0, 200);
      const int out = canvas.createModule("output", 400, 0);
      canvas.connectModules(osc, 0, shaper, 0);
      canvas.connectModules(shaper, 0, out, 0);
      const ModuleCanvas::Stats before = canvas.stats();
      canvas.setModuleControlValue(shaper, "drive", 4.0f);
      const ModuleCanvas::Stats afterDrive = canvas.stats();
      TEST("Drive takes the control fast path",
           afterDrive.publishCount == before.publishCount && afterDrive.paramChangesSent == before.paramChangesSent + 1);
      canvas.setModuleControlValue(shaper, "oversample", 2.0f);
      const ModuleCanvas::Stats afterOversample = canvas.stats();
      const auto graph = canvas.getAudioGraphSnapshot();
      TEST("Oversample republishes and the plan reports its latency",
           afterOversample.publishCount == afterDrive.publishCount + 1 && graph &&
           graph->processPlan.outputLatency == dsp::Oversampler::latency(4));
      TEST("Oversample takes no modulation cable", !canvas.connectModulation(lfo, 0, shaper, "oversample"));
      TEST("Drive still does", canvas.connectModulation(lfo, 0, shaper, "drive"));
   }
}

void test_sound_quality()
{
   printf("\n=== Sound Quality Tests ===\n");
   testBlepShapes();
   testOversamplerLatency();
   testOversampledShaping();
   testOversamplingLatencyInThePlan();
}
