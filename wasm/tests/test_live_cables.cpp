// Live cables: the canvas watches the outputs whose cables are on screen and draws each cable
// from its signal tap. Recorded through the CPU reference backend with hand-made taps, so the
// states (plain, silent, active, a value, a note) are pinned without an engine or a clock.
#include "test_common.h"
#include "BespokeWasm/SignalTaps.h"
#include "BespokeWasm/WidgetPainter.h"
#include "RecordingRenderer.h"

namespace
{
   using CableSignal = ModuleCanvas::CableSignal;
   using CableActivity = ModuleCanvas::CableActivity;

   /** stepsequencer -> oscillator -> gain -> gain (nothing with a meter), an LFO into the first gain's modulation input. */
   struct Scene
   {
      ModuleCanvas canvas;
      int seq = -1, osc = -1, gain = -1, out = -1, lfo = -1;
      std::unique_ptr<SignalTapBus> bus = std::make_unique<SignalTapBus>();

      Scene()
      {
         canvas.setViewTransform(0.0f, 0.0f, 1.0f);
         seq = canvas.createModule("stepsequencer", 20, 60);
         osc = canvas.createModule("oscillator", 320, 60);
         gain = canvas.createModule("gain", 620, 60);
         out = canvas.createModule("gain", 900, 60);
         lfo = canvas.createModule("lfo", 320, 320);
         canvas.connectModules(seq, 0, osc, 0);
         canvas.connectModules(osc, 0, gain, 0);
         canvas.connectModules(gain, 0, out, 0);
         canvas.connectModules(lfo, 0, gain, 1);
      }

      RecordingRenderer draw()
      {
         RecordingRenderer recorder;
         canvas.render(recorder, 1280, 720);
         return recorder;
      }

      /** A bus with one slot per watch of the last frame, all with no signal yet. */
      void adoptWatches()
      {
         const auto watches = canvas.signalWatches();
         *bus = SignalTapBus{};
         bus->count = static_cast<uint32_t>(watches.size());
         for (size_t i = 0; i < watches.size(); ++i)
            resetSignalTap(bus->taps[i], watches[i].moduleId, watches[i].port, SignalTapKind::None);
      }

      SignalTap& tap(int moduleId)
      {
         for (uint32_t i = 0; i < bus->count; ++i)
            if (bus->taps[i].moduleId == moduleId)
               return bus->taps[i];
         static SignalTap none;
         return none;
      }

      void fillSine(int moduleId, float amplitude, float cyclesPerFrame = 0.05f)
      {
         SignalTap& t = tap(moduleId);
         t.kind = static_cast<uint8_t>(SignalTapKind::Audio);
         std::vector<float> samples(static_cast<size_t>(kSignalTapFrames * kSignalTapDecimation));
         for (size_t i = 0; i < samples.size(); ++i)
            samples[i] = amplitude * std::sin(6.2831853f * cyclesPerFrame * static_cast<float>(i) / kSignalTapDecimation);
         writeSignalTap(t, samples.data(), nullptr, static_cast<int>(samples.size()));
      }
   };

   /** The core strip that starts at output `port` of `module` (render offset: the 40 px title bar). */
   const RecordingRenderer::Strip* coreFrom(const RecordingRenderer& recorder, const Module& module, int port = 0)
   {
      const float x = module.portWorldX(true);
      const float y = module.portWorldY(port) + 40.0f;
      for (const auto& strip : recorder.strips)
      {
         if (strip.pass == CablePass::Core && std::fabs(strip.firstX - x) < 0.5f && std::fabs(strip.firstY - y) < 0.5f)
            return &strip;
      }
      return nullptr;
   }

   bool drewTextWith(const RecordingRenderer& recorder, const char* part)
   {
      for (const auto& call : recorder.calls)
         if (call.op == "text" && call.text.find(part) != std::string::npos)
            return true;
      return false;
   }

   void testStoppedDrawsPlainCables()
   {
      Scene scene;
      const RecordingRenderer plain = scene.draw();
      TEST("A stopped transport watches nothing", scene.canvas.signalWatches().empty() && !scene.canvas.hasLiveContent());
      const auto* cable = coreFrom(plain, *scene.canvas.getModule(scene.osc));
      TEST("A stopped cable is the plain curve", cable && cable->halfWidth == 2.5f &&
                                                 scene.canvas.cableSignal(scene.osc, 0) == CableSignal::Plain);

      // Taps fed while stopped (a backend that still runs) change nothing.
      scene.bus->count = 1;
      resetSignalTap(scene.bus->taps[0], scene.osc, 0, SignalTapKind::Audio);
      scene.fillSine(scene.osc, 0.8f);
      scene.canvas.feedSignals(scene.bus.get(), 1.0);
      const RecordingRenderer fed = scene.draw();
      const auto* still = coreFrom(fed, *scene.canvas.getModule(scene.osc));
      TEST("Fed taps draw nothing while stopped",
           still && still->halfWidth == 2.5f && still->count == cable->count && !scene.canvas.hasLiveContent() &&
           plain.count("circle") == fed.count("circle"));
   }

   void testWatchList()
   {
      Scene scene;
      const uint32_t before = scene.canvas.signalWatchGeneration();
      scene.canvas.setTransportPlaying(true);
      scene.draw();
      const auto watches = scene.canvas.signalWatches();
      TEST("Playing watches each output with a cable on screen once",
           watches.size() == 4 && scene.canvas.signalWatchGeneration() != before && scene.canvas.hasLiveContent());
      const uint32_t generation = scene.canvas.signalWatchGeneration();
      scene.draw();
      TEST("An unchanged frame keeps the watch generation", scene.canvas.signalWatchGeneration() == generation);
      TEST("Unfed cables stay plain", scene.canvas.cableSignal(scene.osc, 0) == CableSignal::Plain);

      scene.canvas.setViewTransform(-9000.0f, -9000.0f, 1.0f);
      scene.draw();
      TEST("Cables off screen are not watched", scene.canvas.signalWatches().empty() && !scene.canvas.hasLiveContent());
      scene.canvas.setViewTransform(0.0f, 0.0f, 1.0f);
      scene.draw();
      TEST("Panning back watches them again", scene.canvas.signalWatches().size() == 4);

      scene.canvas.setCableActivity(CableActivity::Off);
      scene.draw();
      TEST("Activity Off watches nothing and asks for no frames",
           scene.canvas.signalWatches().empty() && !scene.canvas.hasLiveContent());
      scene.canvas.setCableActivity(CableActivity::Full);
      scene.canvas.setTransportPlaying(false);
      scene.draw();
      TEST("Stopping drops the watches", scene.canvas.signalWatches().empty() && !scene.canvas.hasLiveContent());

      // More sources than slots: the first kMaxSignalTaps are watched, the rest draw plain.
      ModuleCanvas wide;
      wide.setViewTransform(0.0f, 0.0f, 0.1f);
      const int sink = wide.createModule("output", 3000, 100);
      for (int i = 0; i < kMaxSignalTaps + 6; ++i)
      {
         const int source = wide.createModule("oscillator", 100.0f + 30.0f * static_cast<float>(i % 10),
                                              100.0f + 200.0f * static_cast<float>(i / 10));
         wide.connectModules(source, 0, sink, 0);
      }
      wide.setTransportPlaying(true);
      RecordingRenderer recorder;
      wide.render(recorder, 1280, 720);
      TEST("The watch list stops at the slot count", wide.signalWatches().size() == static_cast<size_t>(kMaxSignalTaps));
   }

   void testAudioCableStates()
   {
      Scene scene;
      const RecordingRenderer stopped = scene.draw();
      const auto* plain = coreFrom(stopped, *scene.canvas.getModule(scene.osc));
      const size_t plainPoints = plain ? plain->count : 0;
      const float plainLength = plain ? plain->length : 0.0f;
      const float plainAlpha = plain ? plain->color.a : 0.0f;
      const auto* plainGain = coreFrom(stopped, *scene.canvas.getModule(scene.gain));

      scene.canvas.setTransportPlaying(true);
      scene.draw();
      scene.adoptWatches();
      scene.fillSine(scene.osc, 0.8f);
      scene.tap(scene.gain).kind = static_cast<uint8_t>(SignalTapKind::Audio); // runs, but silent
      scene.canvas.feedSignals(scene.bus.get(), 1.0);
      const RecordingRenderer live = scene.draw();
      const Module& osc = *scene.canvas.getModule(scene.osc);
      const Module& gain = *scene.canvas.getModule(scene.gain);
      const auto* loud = coreFrom(live, osc);
      const auto* silent = coreFrom(live, gain);
      TEST("A cable with signal is active, one without is silent",
           scene.canvas.cableSignal(scene.osc, 0) == CableSignal::Active &&
           scene.canvas.cableSignal(scene.gain, 0) == CableSignal::Silent);
      TEST("A silent cable is thinner and dimmer than a plain one",
           silent && plainGain && silent->halfWidth < 2.5f * 0.5f && silent->color.a < plainAlpha * 0.5f &&
           silent->count == plainGain->count && std::fabs(silent->length - plainGain->length) < 0.01f);
      TEST("An active cable is wider and brighter than a silent one",
           loud && silent && loud->halfWidth > silent->halfWidth * 2.0f && loud->color.a > silent->color.a * 2.0f);
      const float portY = osc.portWorldY(0) + 40.0f;
      const float endY = gain.portWorldY(0) + 40.0f;
      TEST("Full activity draws the waveform along the cable",
           loud && loud->count > plainPoints && loud->count <= static_cast<size_t>(CableCurve::kMaxSegments + 1) &&
           loud->length > plainLength * 1.04f);
      TEST("The waveform still meets both ports",
           loud && std::fabs(loud->firstY - portY) < 0.01f && std::fabs(loud->lastY - endY) < 0.01f &&
           std::fabs(loud->lastX - gain.portWorldX(false)) < 0.01f);
      const size_t glows = std::count_if(live.strips.begin(), live.strips.end(),
                                         [](const RecordingRenderer::Strip& s)
                                         {
                                            return s.pass == CablePass::Glow;
                                         });
      TEST("Live cables are still one glow and one core each", live.strips.size() == 8 && glows == 4);

      // A quieter signal: thinner and dimmer, but still drawn tall enough to read.
      scene.adoptWatches();
      scene.fillSine(scene.osc, 0.05f);
      scene.canvas.feedSignals(scene.bus.get(), 1.1);
      const RecordingRenderer quietFrame = scene.draw();
      const auto* quiet = coreFrom(quietFrame, osc);
      TEST("Width and brightness follow the level",
           quiet && loud && quiet->halfWidth < loud->halfWidth && quiet->color.a < loud->color.a &&
           quiet->length > plainLength * 1.002f && quiet->length < loud->length);

      scene.canvas.setCableActivity(CableActivity::Subtle);
      const RecordingRenderer subtleFrame = scene.draw();
      const auto* subtle = coreFrom(subtleFrame, osc);
      TEST("Subtle keeps the level but draws no waveform",
           subtle && quiet && subtle->count == plainPoints && subtle->halfWidth == quiet->halfWidth &&
           std::fabs(subtle->length - plainLength) < 0.01f);

      scene.canvas.setCableActivity(CableActivity::Off);
      const RecordingRenderer offFrame = scene.draw();
      const auto* off = coreFrom(offFrame, osc);
      TEST("Off draws the plain cable while playing",
           off && off->halfWidth == 2.5f && off->count == plainPoints && scene.canvas.cableSignal(scene.osc, 0) == CableSignal::Plain);

      // A source the engine does not run (kind None) is a broken cable: dim.
      scene.canvas.setCableActivity(CableActivity::Full);
      scene.draw();
      scene.adoptWatches();
      scene.canvas.feedSignals(scene.bus.get(), 1.2);
      scene.draw();
      TEST("A source that does not run draws as silent", scene.canvas.cableSignal(scene.osc, 0) == CableSignal::Silent);
   }

   void testModulationAndNotes()
   {
      Scene scene;
      scene.canvas.setTransportPlaying(true);
      const RecordingRenderer first = scene.draw();
      const size_t baseCircles = first.count("circle");
      scene.adoptWatches();
      SignalTap& lfo = scene.tap(scene.lfo);
      lfo.kind = static_cast<uint8_t>(SignalTapKind::Modulation);
      lfo.value = 0.5f; // a bipolar LFO: three quarters of the way along
      SignalTap& seq = scene.tap(scene.seq);
      seq.kind = static_cast<uint8_t>(SignalTapKind::Note);
      scene.canvas.feedSignals(scene.bus.get(), 10.0);
      const RecordingRenderer value = scene.draw();

      float cx1 = 0.0f, cy1 = 0.0f, cx2 = 0.0f, cy2 = 0.0f;
      const Module& lfoModule = *scene.canvas.getModule(scene.lfo);
      const Module& gain = *scene.canvas.getModule(scene.gain);
      const CableCurve curve(lfoModule.portWorldX(true), lfoModule.portWorldY(0) + 40.0f, gain.portWorldX(false),
                             gain.portWorldY(1) + 40.0f, 0.2f);
      curve.point(0.04f + 0.92f * 0.75f, cx1, cy1);
      bool dotAtValue = false;
      for (const auto& call : value.calls)
         dotAtValue = dotAtValue || (call.op == "circle" && std::fabs(call.x - cx1) < 0.5f && std::fabs(call.y - cy1) < 0.5f);
      TEST("A modulation cable carries a dot at its value", dotAtValue && value.count("circle") == baseCircles + 2);
      TEST("A note cable with no note yet draws no dot", scene.canvas.cableSignal(scene.seq, 0) == CableSignal::Active);

      lfo.value = -1.0f;
      scene.canvas.feedSignals(scene.bus.get(), 10.0);
      const RecordingRenderer low = scene.draw();
      curve.point(0.04f, cx2, cy2);
      bool dotAtStart = false;
      for (const auto& call : low.calls)
         dotAtStart = dotAtStart || (call.op == "circle" && std::fabs(call.x - cx2) < 0.5f && std::fabs(call.y - cy2) < 0.5f);
      TEST("The dot follows the value", dotAtStart);

      // A tap with a phase moves its module's panel: the LFO's dot, the sequencer's step.
      lfo.phase = 0.25f;
      seq.phase = 5.5f / 16.0f;
      scene.canvas.feedSignals(scene.bus.get(), 10.0);
      const RecordingRenderer phased = scene.draw();
      TEST("Modules learn where they are in their cycle",
           lfoModule.livePhase() == 0.25f && scene.canvas.getModule(scene.seq)->livePhase() == 5.5f / 16.0f &&
           scene.canvas.getModule(scene.osc)->livePhase() < 0.0f);
      TEST("The LFO draws a dot on its wave and the sequencer outlines its step",
           phased.count("circle") == low.count("circle") + 1 && phased.count("stroke") == low.count("stroke") + 1);
      lfo.phase = -1.0f;
      seq.phase = -1.0f;
      scene.canvas.feedSignals(scene.bus.get(), 10.0);
      TEST("...and forget it when the tap stops saying", lfoModule.livePhase() < 0.0f);

      // Two note-ons arrive: each travels the cable in its pitch's colour, then is gone.
      writeSignalTapEvent(seq, 60, 1.0f);
      writeSignalTapEvent(seq, 67, 0.5f);
      scene.canvas.feedSignals(scene.bus.get(), 10.0);
      const RecordingRenderer struck = scene.draw();
      TEST("A note-on starts a dot on its cable", struck.count("circle") == baseCircles + 2 + 4);
      const Module& seqModule = *scene.canvas.getModule(scene.seq);
      const Module& osc = *scene.canvas.getModule(scene.osc);
      const CableCurve noteCurve(seqModule.portWorldX(true), seqModule.portWorldY(0) + 40.0f, osc.portWorldX(false),
                                 osc.portWorldY(0) + 40.0f, 0.2f);
      const auto dotAt = [&](const RecordingRenderer& recorder, float t, Color* color)
      {
         float x = 0.0f, y = 0.0f;
         noteCurve.point(t, x, y);
         for (size_t i = 0; i + 1 < recorder.calls.size(); ++i)
         {
            const auto& call = recorder.calls[i];
            // Not the port's own circle (Module::kPortRadius).
            if (call.op == "circle" && call.w != Module::kPortRadius && std::fabs(call.x - x) < 0.5f &&
                std::fabs(call.y - y) < 0.5f)
            {
               if (color)
                  *color = recorder.calls[i + 1].color;
               return true;
            }
         }
         return false;
      };
      TEST("It starts at the source port", dotAt(struck, 0.0f, nullptr));
      scene.canvas.feedSignals(scene.bus.get(), 10.0 + 0.16);
      const RecordingRenderer halfway = scene.draw();
      TEST("Half its time later it is half way", dotAt(halfway, 0.5f, nullptr) && !dotAt(halfway, 0.0f, nullptr));
      scene.canvas.feedSignals(scene.bus.get(), 10.0 + 0.4);
      const RecordingRenderer done = scene.draw();
      TEST("Then it is gone", done.count("circle") == baseCircles + 2);

      // C and G get different colours.
      SignalTap& again = scene.tap(scene.seq);
      writeSignalTapEvent(again, 60, 1.0f);
      scene.canvas.feedSignals(scene.bus.get(), 20.0);
      Color c, g;
      const bool hadC = dotAt(scene.draw(), 0.0f, &c);
      scene.canvas.feedSignals(scene.bus.get(), 21.0);
      writeSignalTapEvent(again, 67, 1.0f);
      scene.canvas.feedSignals(scene.bus.get(), 22.0);
      const bool hadG = dotAt(scene.draw(), 0.0f, &g);
      TEST("Notes are coloured by pitch", hadC && hadG && (std::fabs(c.r - g.r) + std::fabs(c.g - g.g) + std::fabs(c.b - g.b)) > 0.3f);
   }

   void testHoverScope()
   {
      Scene scene;
      scene.canvas.setTransportPlaying(true);
      scene.draw();
      scene.adoptWatches();
      scene.fillSine(scene.osc, 0.5f);
      scene.canvas.feedSignals(scene.bus.get(), 1.0);
      const Module& osc = *scene.canvas.getModule(scene.osc);
      const Module& gain = *scene.canvas.getModule(scene.gain);
      float x = 0.0f, y = 0.0f;
      CableCurve(osc.portWorldX(true), osc.portWorldY(0) + 40.0f, gain.portWorldX(false), gain.portWorldY(0) + 40.0f, 0.2f)
      .point(0.5f, x, y);
      const RecordingRenderer away = scene.draw();
      TEST("No scope without the pointer on a cable", !drewTextWith(away, "peak"));
      scene.canvas.onMouseMove(x, y, x - 1.0f, y);
      const RecordingRenderer hovered = scene.draw();
      // A 0.5 sine: peak -6.0 dB, RMS -9.0 dB.
      TEST("Hovering a cable shows peak and RMS in dB", drewTextWith(hovered, "peak -6.0 dB") && drewTextWith(hovered, "rms -9.0 dB"));
      scene.canvas.onMouseMove(x, y + 120.0f, x, y);
      const RecordingRenderer left = scene.draw();
      TEST("Moving off the cable hides the scope", !drewTextWith(left, "peak"));
      scene.canvas.onMouseMove(x, y, x, y + 120.0f);
      scene.canvas.setTransportPlaying(false);
      const RecordingRenderer stopped = scene.draw();
      TEST("A stopped transport shows no scope", !drewTextWith(stopped, "peak"));
   }

   void testModulatedControlShowsItsLiveValue()
   {
      ModuleCanvas canvas;
      canvas.setViewTransform(0.0f, 0.0f, 1.0f);
      const int lfo = canvas.createModule("lfo", 20, 60);
      const int comp = canvas.createModule("pingpongdelay", 320, 60);
      canvas.connectModulation(lfo, 0, comp, "mix", 0.5f);
      canvas.setModuleControlValue(comp, "mix", 0.25f);
      canvas.setTransportPlaying(true);
      RecordingRenderer first;
      canvas.render(first, 1280, 720);
      const size_t plainRects = first.count("rect");

      SignalTapBus bus;
      bus.count = 1;
      resetSignalTap(bus.taps[0], lfo, 0, SignalTapKind::Modulation);
      bus.taps[0].value = 1.0f; // bipolar source, unipolar cable: the full depth
      canvas.feedSignals(&bus, 1.0);
      RecordingRenderer live;
      canvas.render(live, 1280, 720);
      float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
      const bool hasRect = canvas.getModule(comp)->controlTrack("mix", x, y, w, h);
      // 0.25 plus half of a 0..1 control: the mark sits three quarters along the track, from its
      // top to the bottom of the range bar under it.
      bool markAtLiveValue = false;
      for (const auto& call : live.calls)
      {
         markAtLiveValue = markAtLiveValue || (call.op == "rect" && std::fabs(call.h - (h + 3.0f)) < 0.01f && call.w < 4.0f &&
                                               std::fabs(call.x + call.w * 0.5f - (x + w * 0.75f)) < 0.5f);
      }
      TEST("A modulated control marks its live value over its set value",
           hasRect && markAtLiveValue && live.count("rect") == plainRects + 2);

      // A knob shows the same as a ring around it: the swept range, and a dot at the live value.
      ModuleCanvas knobs;
      knobs.setViewTransform(0.0f, 0.0f, 1.0f);
      const int source = knobs.createModule("lfo", 20, 60);
      const int compressor = knobs.createModule("compressor", 320, 60);
      knobs.connectModulation(source, 0, compressor, "ratio", 0.5f);
      knobs.setTransportPlaying(true);
      RecordingRenderer still;
      knobs.render(still, 1280, 720);
      float cx = 0.0f, cy = 0.0f, radius = 0.0f;
      const bool isKnob = knobs.getModule(compressor)->controlKnob("ratio", cx, cy, radius);
      const float ring = radius + Module::kKnobRingGap;
      const auto onRing = [&](const RecordingRenderer::Call& call, float px, float py)
      {
         (void)call;
         return std::fabs(std::hypot(px - cx, py - (cy + 40.0f)) - ring) < 0.05f;
      };
      size_t ringLines = 0;
      for (const auto& call : still.calls)
         ringLines += call.op == "line" && onRing(call, call.x, call.y) && onRing(call, call.x + call.w, call.y + call.h) ? 1 : 0;
      bus.taps[0].moduleId = source;
      knobs.feedSignals(&bus, 1.0);
      RecordingRenderer moving;
      knobs.render(moving, 1280, 720);
      size_t ringDots = 0;
      for (const auto& call : moving.calls)
         ringDots += call.op == "circle" && call.w < 4.0f && onRing(call, call.x, call.y) ? 1 : 0;
      TEST("A modulated knob has a depth ring, and a dot on it at its live value", isKnob && ringLines >= 6 && ringDots == 1);
   }
}

void test_live_cables()
{
   printf("\n=== Live cables ===\n");
   testStoppedDrawsPlainCables();
   testWatchList();
   testAudioCableStates();
   testModulationAndNotes();
   testHoverScope();
   testModulatedControlShowsItsLiveValue();
}
