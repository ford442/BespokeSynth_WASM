#include "RecordingRenderer.h"
#include "BespokeWasm/modules/VisualizerPanels.h"
#include "BespokeWasm/adapters/ChordDisplayerModuleAdapter.h"
#include "BespokeWasm/DesktopSavestate.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/ModuleFactory.h"
#include "test_common.h"
#include "BespokeWasm/NoteScheduling.h"
#include "BespokeWasm/adapters/DrumSynthModuleAdapter.h"
#include "BespokeWasm/adapters/MultibandCompressorModuleAdapter.h"
#include "BespokeWasm/adapters/EuclideanSequencerModuleAdapter.h"
#include "BespokeWasm/adapters/NoteLooperModuleAdapter.h"
#include "BespokeWasm/adapters/PlaySequencerModuleAdapter.h"

#include <string>

// --- Catalog wave 5: sequencers, note effects ---

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr float kBpm = 120.0f;
   /** Block length in beats at 512 frames, 48 kHz and 120 bpm. */
   constexpr double kBlockBeats = 512.0 / kRate * kBpm / 60.0;

   struct Timed
   {
      double beat;
      int pitch;
      float velocity;
      bool on;
      int port;
   };

   /** One adapter's params and state, run block by block like the engine runs it. */
   struct Rig
   {
      const WasmModuleAdapter& adapter;
      std::vector<uint8_t> params;
      std::vector<uint8_t> runtime;
      double beat = 0.0;
      bool ordered = true;
      bool clocked = false; // a cable at the Clock input

      /** The transport stops and starts again from beat 0. */
      void restart()
      {
         adapter.stopRuntimeState(runtimePtr());
         beat = 0.0;
      }

      explicit Rig(const char* type, const WasmControlMap& controls = {})
      : adapter(*WasmModuleAdapterRegistry::instance().find(type))
      {
         params.resize(adapter.paramsSize() + 8);
         runtime.resize(adapter.runtimeStateSize() + 8);
         set(controls);
         adapter.initRuntimeState(runtimePtr());
      }
      ~Rig() { adapter.destroyRuntimeState(runtimePtr()); }

      static void* align(std::vector<uint8_t>& bytes)
      {
         auto address = reinterpret_cast<uintptr_t>(bytes.data());
         return reinterpret_cast<void*>((address + 7u) & ~uintptr_t{ 7 });
      }
      void* paramsPtr() { return align(params); }
      void* runtimePtr() { return align(runtime); }

      void set(const WasmControlMap& controls) { adapter.fillParams(7, controls, {}, paramsPtr()); }

      /** Runs blocks up to `until` beats; `input` events (by timeBeats) go into their block. */
      std::vector<Timed> run(double until, const std::vector<WasmNoteEvent>& input = {}, const std::vector<WasmPulseEvent>& pulses = {})
      {
         std::vector<Timed> out;
         static const WasmPulseEvent kQuietClock{};
         clocked = clocked || !pulses.empty();
         while (beat < until - 1.0e-9)
         {
            const double end = std::min(until, beat + kBlockBeats);
            std::vector<WasmNoteEvent> in;
            for (const auto& event : input)
            {
               if (event.timeBeats >= beat && event.timeBeats < end)
                  in.push_back(event);
            }
            std::vector<WasmPulseEvent> pulsed;
            for (const auto& pulse : pulses)
            {
               if (pulse.timeBeats >= beat && pulse.timeBeats < end)
                  pulsed.push_back(pulse);
            }
            WasmNoteEvent events[64];
            int count = 0;
            if (adapter.audioRole() == WasmAudioRole::NoteProcessor)
            {
               WasmNoteProcessBlock block;
               block.beatStart = beat;
               block.beatEnd = end;
               block.bpm = kBpm;
               block.sampleRate = kRate;
               block.numSamples = 512;
               block.notes = in.empty() ? nullptr : in.data();
               block.noteCount = static_cast<int>(in.size());
               adapter.processNotes(runtimePtr(), paramsPtr(), block, events, 64, count);
            }
            else
            {
               const WasmPulseEvent* quiet = clocked ? &kQuietClock : nullptr;
               adapter.emitNotesForBeatRange(runtimePtr(), paramsPtr(), beat, end, events, 64, count,
                                             pulsed.empty() ? quiet : pulsed.data(), static_cast<int>(pulsed.size()));
            }
            double last = -1.0e9;
            for (int i = 0; i < count; ++i)
            {
               const WasmNoteEvent& e = events[i];
               if (isExpressionEvent(e) || isPitchBendEvent(e))
                  continue;
               // Events that carry a beat come out in time order.
               if (e.timeBeats >= 0.0)
               {
                  ordered = ordered && e.timeBeats >= last - 1.0e-6;
                  last = e.timeBeats;
               }
               out.push_back({ e.timeBeats >= 0.0 ? e.timeBeats : beat, e.pitch, e.velocity, e.isNoteOn, e.outputPort });
            }
            beat = end;
         }
         return out;
      }
   };

   WasmNoteEvent key(double beat, int pitch, float velocity = 1.0f)
   {
      WasmNoteEvent e;
      e.pitch = pitch;
      e.velocity = velocity;
      e.isNoteOn = velocity > 0.0f;
      e.timeBeats = beat;
      return e;
   }

   std::vector<Timed> ons(const std::vector<Timed>& events, int port = -1)
   {
      std::vector<Timed> out;
      for (const auto& e : events)
      {
         if (e.on && (port < 0 || e.port == port))
            out.push_back(e);
      }
      return out;
   }

   /** Every note-on has had its note-off (per pitch and port). */
   bool balanced(const std::vector<Timed>& events)
   {
      std::map<std::pair<int, int>, int> open;
      for (const auto& e : events)
         open[{ e.pitch, e.port }] += e.on ? 1 : -1;
      for (const auto& entry : open)
      {
         if (entry.second != 0)
            return false;
      }
      return true;
   }

   bool beatsAre(const std::vector<Timed>& events, const std::vector<double>& beats)
   {
      if (events.size() != beats.size())
         return false;
      for (size_t i = 0; i < beats.size(); ++i)
      {
         if (std::fabs(events[i].beat - beats[i]) > 1.0e-5)
            return false;
      }
      return true;
   }

   std::vector<int> pitchesOf(const std::vector<Timed>& events)
   {
      std::vector<int> out;
      for (const auto& e : events)
         out.push_back(e.pitch);
      return out;
   }

   void testRegistration()
   {
      const std::vector<const char*> types = { "notehumanizer", "notedelayer", "notelatch", "notestrummer", "velocityscaler",
                                               "unstablepitch", "euclideansequencer", "circlesequencer", "polyrhythms",
                                               "notelooper", "m185sequencer", "slidersequencer", "playsequencer" };
      bool all = true;
      bool fits = true;
      for (const char* type : types)
      {
         const auto* adapter = WasmModuleAdapterRegistry::instance().find(type);
         all = all && adapter != nullptr;
         if (adapter && adapter->tapKind() == WasmTapKind::Data)
            fits = fits && adapter->runtimeStateSize() > 0;
      }
      TEST("Wave 5 note modules are registered", all);
      TEST("Wave 5 data-tap modules keep state", fits);
   }

   void testEuclidean()
   {
      std::string pattern;
      for (int i = 0; i < 8; ++i)
         pattern += EuclideanSequencerModuleAdapter::isHit(8, 3, 0, i) ? '1' : '0';
      TEST("Euclidean E(3,8) is 10010100", pattern == "10010100");
      pattern.clear();
      for (int i = 0; i < 8; ++i)
         pattern += EuclideanSequencerModuleAdapter::isHit(8, 3, 3, i) ? '1' : '0';
      TEST("Euclidean rotation turns the ring left", pattern == "10100100");

      Rig rig("euclideansequencer",
              { { "steps0", 8 }, { "onsets0", 3 }, { "note0", 48 }, { "onsets1", 0 }, { "onsets2", 0 }, { "onsets3", 0 } });
      const auto out = rig.run(8.0);
      TEST("Euclidean ring spreads its hits over one measure",
           beatsAre(ons(out), { 0.0, 1.5, 2.5, 4.0, 5.5, 6.5 }));
      TEST("Euclidean notes are tagged with their ring's output", ons(out, 1).size() == 6);
      TEST("Euclidean events are in time order", rig.ordered);
      const auto rest = rig.run(8.5);
      std::vector<Timed> whole = out;
      whole.insert(whole.end(), rest.begin(), rest.end());
      TEST("Euclidean note-offs match its note-ons", ons(whole).size() == 7);

      rig.set({ { "offset0", 0.25f } });
      Rig shifted("euclideansequencer",
                  { { "steps0", 4 }, { "onsets0", 1 }, { "offset0", 0.25f }, { "onsets1", 0 }, { "onsets2", 0 }, { "onsets3", 0 } });
      TEST("Euclidean positive offset plays earlier", beatsAre(ons(shifted.run(4.0)), { 3.0 }));
   }

   void testGridSequencers()
   {
      // Ring 1: four steps a measure, steps 1 and 3 on.
      Rig circle("circlesequencer", { { "ring0a", 5 }, { "note0", 60 } });
      const auto circled = circle.run(4.5);
      TEST("Circle ring plays its lit steps", beatsAre(ons(circled), { 0.0, 2.0, 4.0 }));
      TEST("Circle notes end", balanced(circled));
      Rig rotated("circlesequencer", { { "ring0a", 1 }, { "rotation0", 1 } });
      TEST("Circle rotation turns the ring", beatsAre(ons(rotated.run(4.0)), { 3.0 }));
      Rig single("circlesequencer", { { "length0", 1 }, { "ring0a", 1 } });
      TEST("Circle ring of one step plays once a measure", beatsAre(ons(single.run(8.0)), { 0.0, 4.0 }));
      Rig silent("circlesequencer");
      TEST("Empty circle sequencer is silent", silent.run(4.0).empty());

      // Three against four.
      Rig poly("polyrhythms",
               { { "length0", 3 }, { "row0a", 7 }, { "note0", 40 }, { "length1", 4 }, { "row1a", 15 }, { "note1", 41 } });
      const auto polyrhythm = poly.run(4.0);
      std::vector<double> threes;
      std::vector<double> fours;
      for (const auto& e : ons(polyrhythm))
         (e.pitch == 40 ? threes : fours).push_back(e.beat);
      TEST("Polyrhythm rows divide the measure by their own length",
           threes.size() == 3 && std::fabs(threes[1] - 4.0 / 3.0) < 1.0e-5 && fours.size() == 4 &&
           std::fabs(fours[1] - 1.0) < 1.0e-5);
      TEST("Polyrhythm events are in time order", poly.ordered);

      Rig slider("slidersequencer",
                 { { "vel0", 0.5f }, { "time0", 0.0f }, { "vel2", 0.8f }, { "time2", 0.6f }, { "vel4", 0.0f }, { "vel6", 0.0f }, { "division", 2 } });
      const auto slid = slider.run(4.0);
      TEST("Slider lines fire at their positions in the divided measure", beatsAre(ons(slid), { 0.0, 1.2, 2.0, 3.2 }));
      TEST("Slider velocities are per line", ons(slid).size() == 4 && std::fabs(ons(slid)[1].velocity - 0.8f) < 1.0e-5f);
   }

   void testM185()
   {
      // repeat x2, hold x2, once x2, rest x1; the last stage is skipped (no pulses).
      Rig rig("m185sequencer",
              { { "pulses0", 2 }, { "gate0", 0 }, { "pitch0", 40 }, { "pulses1", 2 }, { "gate1", 2 }, { "pitch1", 41 }, { "pulses2", 2 }, { "gate2", 1 }, { "pitch2", 42 }, { "pulses3", 1 }, { "gate3", 3 }, { "pulses4", 0 }, { "pulses5", 0 }, { "pulses6", 0 }, { "pulses7", 0 } });
      // Seven eighth-note ticks, then the first two of the next round.
      const auto out = rig.run(4.4);
      const auto starts = ons(out);
      TEST("M185 gate styles decide which ticks play", pitchesOf(starts) == std::vector<int>({ 40, 40, 41, 42, 40, 40 }));
      TEST("M185 ticks on its interval", beatsAre(starts, { 0.0, 0.5, 1.0, 2.0, 3.5, 4.0 }));
      double holdEnd = -1.0;
      double onceEnd = -1.0;
      for (const auto& e : out)
      {
         if (!e.on && e.pitch == 41)
            holdEnd = e.beat;
         if (!e.on && e.pitch == 42)
            onceEnd = e.beat;
      }
      TEST("M185 hold lasts its whole stage", std::fabs(holdEnd - 2.0) < 1.0e-5);
      TEST("M185 once lasts one tick", std::fabs(onceEnd - 2.5) < 1.0e-5);

      Rig pulsed("m185sequencer");
      std::vector<WasmPulseEvent> pulses(2);
      pulses[0].timeBeats = 0.1;
      pulses[1].timeBeats = 1.7;
      pulses[1].strength = 0.5f;
      const auto stepped = pulsed.run(4.0, {}, pulses);
      TEST("M185 follows its Clock input instead of the transport",
           ons(stepped).size() <= 3 && ons(stepped).size() >= 2 && std::fabs(ons(stepped).back().velocity - 0.5f) < 1.0e-5f);
   }

   /** Sequences that leave a release behind, on each of the ways it can go missing. */
   void testNoStuckNotes()
   {
      const auto bend = [](double beat, int pitch)
      {
         WasmNoteEvent e = key(beat, pitch);
         e.kind = NoteEventKind::PitchBend;
         e.pitchBend = 0.5f;
         return e;
      };
      std::vector<WasmNoteEvent> flood = { key(0.0, 60) };
      for (int i = 1; i <= 400; ++i)
         flood.push_back(bend(0.004 * i, 60));
      flood.push_back(key(1.7, 60, 0.0f));
      for (const char* type : { "notedelayer", "notehumanizer" })
      {
         Rig rig(type, { { "delay", 1.0f }, { "time", 500.0f } });
         std::vector<Timed> out;
         // A few events a block, as they would arrive.
         for (const auto& event : flood)
         {
            const auto part = rig.run(event.timeBeats + 0.001, { event });
            out.insert(out.end(), part.begin(), part.end());
         }
         const auto tail = rig.run(8.0);
         out.insert(out.end(), tail.begin(), tail.end());
         TEST((std::string(type) + ": a stream of bends cannot push out a release").c_str(),
              out.size() == 2 && out[0].on && !out[1].on);
      }

      Rig delayed("notedelayer", { { "delay", 0.25f } });
      delayed.run(1.2, { key(0.0, 60), key(1.1, 60, 0.0f), key(1.15, 64) });
      delayed.restart();
      const auto resumed = delayed.run(4.0);
      TEST("Delayer releases what had sounded after Stop, and drops what had not",
           resumed.size() == 1 && !resumed[0].on && resumed[0].pitch == 60);

      Rig latch("notelatch");
      latch.run(1.0, { key(0.0, 60) });
      latch.restart();
      const auto unlatched = latch.run(1.0, { key(0.5, 60) });
      TEST("Latch still releases a note after Stop", unlatched.size() == 1 && !unlatched[0].on);

      Rig unstable("unstablepitch");
      unstable.run(1.0, { key(0.0, 60) });
      unstable.restart();
      const auto late = unstable.run(1.0, { key(0.5, 60, 0.0f) });
      TEST("Unstable pitch passes a release after Stop", late.size() == 1 && !late[0].on);

      Rig euclid("euclideansequencer");
      const auto cut = euclid.run(0.1);
      euclid.restart();
      const auto again = euclid.run(0.1);
      TEST("A sequencer ends its cut-off note after Stop",
           ons(cut).size() >= 1 && again.size() > cut.size() && !again.front().on);

      Rig m185("m185sequencer", { { "gate0", 2 }, { "pulses0", 8 } });
      m185.run(1.0);
      m185.set({ { "interval", 13 } });
      const auto none = m185.run(2.0);
      TEST("M185 releases its note when nothing will tick it", none.size() == 1 && !none[0].on);

      Rig unplugged("m185sequencer");
      std::vector<WasmPulseEvent> tick(1);
      tick[0].timeBeats = 0.1;
      unplugged.run(1.0, {}, tick);
      unplugged.clocked = false;
      TEST("M185 returns to the transport when the clock is unplugged", ons(unplugged.run(3.0)).size() >= 3);

      const auto finger = [](double beat, int noteId, float velocity)
      {
         WasmNoteEvent e = key(beat, 60, velocity);
         e.noteId = noteId;
         e.pitchBend = velocity > 0.0f ? 0.25f * static_cast<float>(noteId) : 0.0f;
         return e;
      };
      Rig strum("notestrummer", { { "strum", 0.0f } });
      strum.run(1.0, { finger(0.0, 1, 1.0f), finger(0.0, 2, 1.0f) });
      strum.set({ { "strum", 0.9f } });
      const auto both = strum.run(1.5);
      const auto first = strum.run(2.0, { finger(1.6, 1, 0.0f) });
      const auto second = strum.run(2.5, { finger(2.1, 2, 0.0f) });
      TEST("Strummer releases each gesture on a shared key",
           ons(both).size() == 2 && first.size() == 1 && !first[0].on && second.size() == 1 && !second[0].on);
   }

   void testLooper()
   {
      Rig rig("notelooper", { { "write", 1 } });
      const auto first = rig.run(4.0, { key(1.0, 60), key(1.5, 60, 0.0f) });
      TEST("Looper passes input through", ons(first).size() == 1 && balanced(first));
      const auto second = rig.run(8.0);
      TEST("Looper plays the recording a loop later", beatsAre(ons(second), { 5.0 }) && balanced(second));

      rig.set({ { "write", 0 }, { "mute", 1 } });
      TEST("Muted looper is silent", rig.run(12.0).empty());
      rig.set({ { "mute", 0 } });
      TEST("Unmuted looper still has its loop", ons(rig.run(16.0)).size() == 1);

      rig.adapter.stopRuntimeState(rig.runtimePtr());
      rig.beat = 0.0;
      const auto afterStop = rig.run(4.0);
      TEST("Looper keeps its recording across Stop", beatsAre(ons(afterStop), { 1.0 }));

      // The key being held takes the pitch from the loop.
      const auto held = rig.run(8.0, { key(4.5, 60), key(6.0, 60, 0.0f) });
      TEST("Looper does not double a held key", ons(held).size() == 1 && balanced(held));

      uint8_t data[kTapDataBytes] = {};
      rig.adapter.writeTapData(rig.runtimePtr(), rig.paramsPtr(), data);
      TEST("Looper reports its loop to the panel", data[0] == 1 && data[4] == 60 && data[2] == 1);

      rig.set({ { "mute", 1 }, { "write", 1 } });
      rig.run(12.0);
      rig.set({ { "mute", 0 }, { "write", 0 } });
      TEST("Del with write erases under the playhead", rig.run(16.0).empty());

      rig.set({ { "write", 1 } });
      rig.run(20.0, { key(17.0, 62), key(17.5, 62, 0.0f) });
      rig.set({ { "write", 0 }, { "clear", 1 } });
      TEST("Clear empties the loop", rig.run(24.0).empty());
   }

   void testPlaySequencer()
   {
      // Lane 3 (pitch 3) on steps 1 and 5 of a one-measure 8th-note grid.
      Rig rig("playsequencer", { { "interval", 2 }, { "lane3a", 17 } });
      const auto out = rig.run(4.0);
      TEST("Play sequencer plays its grid", beatsAre(ons(out), { 0.0, 2.0 }) && ons(out)[0].pitch == 3);
      TEST("Play sequencer notes last half a step", balanced(out) && std::fabs(out[1].beat - 0.25) < 1.0e-5);

      Rig writing("playsequencer", { { "interval", 2 }, { "write", 1 } });
      const auto recorded = writing.run(4.0, { key(0.7, 5), key(0.8, 5, 0.0f) });
      TEST("A lane note plays on the next step", beatsAre(ons(recorded), { 1.0 }));
      const auto again = writing.run(8.0);
      TEST("A written note repeats before the controls have it", beatsAre(ons(again), { 5.0 }));
      uint8_t data[kTapDataBytes] = {};
      writing.adapter.writeTapData(writing.runtimePtr(), writing.paramsPtr(), data);
      TEST("Play sequencer reports the written cell", data[5 * 8] == (1 << 2));

      Rig sustained("playsequencer", { { "interval", 2 }, { "sustain", 1 }, { "lane0a", 3 } });
      const auto tied = sustained.run(2.0);
      TEST("Sustain ties neighbouring cells into one note",
           tied.size() == 2 && tied[0].on && !tied[1].on && std::fabs(tied[1].beat - 1.0) < 1.0e-5);

      writing.set({ { "write", 1 }, { "mutes", 1 << 5 } });
      writing.run(12.0);
      writing.set({ { "write", 0 }, { "mutes", 0 } });
      TEST("A muted lane is erased while writing", writing.run(16.0).empty());
   }

   void testNoteEffects()
   {
      const std::vector<WasmNoteEvent> phrase = { key(0.0, 60, 0.5f), key(0.5, 60, 0.0f) };

      Rig delayer("notedelayer", { { "delay", 0.25f } });
      const auto delayed = delayer.run(3.0, phrase);
      TEST("Delayer shifts notes by a measure fraction",
           delayed.size() == 2 && std::fabs(delayed[0].beat - 1.0) < 1.0e-5 && std::fabs(delayed[1].beat - 1.5) < 1.0e-5);
      Rig millis("notedelayer", { { "units", 1 }, { "delayms", 250.0f } });
      TEST("Delayer in milliseconds", beatsAre(ons(millis.run(2.0, phrase)), { 0.5 }));

      Rig humanizer("notehumanizer", { { "time", 200.0f }, { "velocity", 0.5f } });
      const auto humanized = humanizer.run(3.0, phrase);
      TEST("Humanizer delays a note and its release alike",
           humanized.size() == 2 && humanized[0].beat >= 0.0 && humanized[0].beat <= 0.4 + 1.0e-5 &&
           std::fabs((humanized[1].beat - humanized[0].beat) - 0.5) < 1.0e-5);
      TEST("Humanizer varies velocity within range",
           !humanized.empty() && humanized[0].velocity >= 0.25f - 1.0e-5f && humanized[0].velocity <= 0.75f + 1.0e-5f);

      Rig latch("notelatch");
      const auto latched = latch.run(4.0, { key(0.0, 60), key(0.2, 60, 0.0f), key(1.0, 60), key(1.2, 60, 0.0f) });
      TEST("Latch holds a note until it is played again",
           latched.size() == 2 && latched[0].on && !latched[1].on && std::fabs(latched[1].beat - 1.0) < 1.0e-5);

      Rig scaler("velocityscaler", { { "scale", 0.5f } });
      TEST("Velocity scaler scales note-ons", ons(scaler.run(1.0, phrase))[0].velocity == 0.25f);

      Rig strummer("notestrummer", { { "strum", 0.0f } });
      const auto waiting = strummer.run(1.0, { key(0.0, 60), key(0.0, 64), key(0.0, 67) });
      TEST("Strummer holds notes until the strum passes them", waiting.empty());
      strummer.set({ { "strum", 0.5f } });
      const auto partly = strummer.run(1.5);
      strummer.set({ { "strum", 1.0f } });
      const auto rest = strummer.run(2.0);
      TEST("Strumming plays notes in order", pitchesOf(partly) == std::vector<int>({ 60, 64 }) && pitchesOf(rest) == std::vector<int>({ 67 }));
      const auto released = strummer.run(2.5, { key(2.1, 64, 0.0f) });
      TEST("Strummer releases at once", released.size() == 1 && !released[0].on && released[0].pitch == 64);

      Rig unstable("unstablepitch", { { "amount", 1.0f }, { "warble", 1.0f } });
      const auto wandering = unstable.run(2.0, { key(0.0, 60), key(1.0, 60, 0.0f) });
      TEST("Unstable pitch passes the notes", wandering.size() == 2 && balanced(wandering));
   }

   void testModuleTaps()
   {
      AudioGraphSnapshot graph;
      graph.transportPlaying = true;
      graph.transportBPM = 120.0f;
      appendAudioGraphNode(graph, 1, "notelooper", true, { { "write", 1 } }, {});
      appendAudioGraphNode(graph, 2, "oscillator", true, {}, {});
      compileAudioProcessPlan(graph, graph.processPlan);
      AudioGraphEngine engine;
      engine.prepareForBlock(512, 128, 32);
      engine.prepareRuntimeStates(graph);
      const TapBus* bus = engine.tapBus();
      const ModuleTap* looper = bus ? findTap(*bus, 1) : nullptr;
      TEST("A watched module gets a tap", looper != nullptr);
      TEST("Other modules get none", bus && !findTap(*bus, 2));
   }
}

void test_catalog_wave5_notes()
{
   printf("\n--- Catalog wave 5: sequencers and note effects ---\n");
   testRegistration();
   testEuclidean();
   testGridSequencers();
   testM185();
   testNoStuckNotes();
   testLooper();
   testPlaySequencer();
   testNoteEffects();
   testModuleTaps();
}

namespace
{
   /** An audio adapter run block by block: notes go into the first block, audio in and out in place. */
   struct AudioRig
   {
      Rig rig;
      std::vector<float> left;
      std::vector<float> right;

      explicit AudioRig(const char* type, const WasmControlMap& controls = {})
      : rig(type, controls)
      {
      }

      /** `input` (both channels) or silence, `frames` long, in 128-frame blocks. */
      void run(size_t frames, const std::vector<float>& input = {}, const std::vector<WasmNoteEvent>& notes = {})
      {
         left.assign(frames, 0.0f);
         right.assign(frames, 0.0f);
         std::copy(input.begin(), input.begin() + static_cast<long>(std::min(input.size(), frames)), left.begin());
         right = left;
         for (size_t at = 0; at < frames; at += 128)
         {
            WasmAudioProcessContext context;
            context.sampleRate = kRate;
            context.numSamples = static_cast<int>(std::min<size_t>(128, frames - at));
            context.numChannels = 2;
            context.inputChannels = 2;
            if (at == 0 && !notes.empty())
            {
               context.notes = notes.data();
               context.noteCount = static_cast<int>(notes.size());
               context.hasNoteCable = true;
            }
            float* channels[2] = { left.data() + at, right.data() + at };
            rig.adapter.processAudio(rig.runtimePtr(), rig.paramsPtr(), channels, context);
         }
      }

      float rms(size_t from, size_t to) const
      {
         double sum = 0.0;
         for (size_t i = from; i < to && i < left.size(); ++i)
            sum += static_cast<double>(left[i]) * left[i];
         return static_cast<float>(std::sqrt(sum / static_cast<double>(to - from)));
      }

      bool finite() const
      {
         for (size_t i = 0; i < left.size(); ++i)
         {
            if (!std::isfinite(left[i]) || !std::isfinite(right[i]) || std::fabs(left[i]) > 16.0f)
               return false;
         }
         return true;
      }
   };

   std::vector<float> sine(size_t frames, float frequency, float gain)
   {
      std::vector<float> out(frames);
      for (size_t i = 0; i < frames; ++i)
         out[i] = gain * std::sin(2.0f * 3.14159265f * frequency * static_cast<float>(i) / kRate);
      return out;
   }

   int risingCrossings(const std::vector<float>& signal, size_t from, size_t to)
   {
      int count = 0;
      for (size_t i = from + 1; i < to; ++i)
         count += signal[i - 1] < 0.0f && signal[i] >= 0.0f ? 1 : 0;
      return count;
   }

   void testMultitapDelay()
   {
      AudioRig delay("multitapdelay",
                     { { "delay1", 10.0f }, { "gain1", 0.5f }, { "feedback1", 0.0f }, { "delay2", 20.0f }, { "gain2", 0.25f }, { "gain3", 0.0f } });
      delay.run(2048, { 1.0f });
      TEST("Multitap: dry signal passes", std::fabs(delay.left[0] - 1.0f) < 1.0e-5f);
      TEST("Multitap: each tap echoes at its time and level",
           std::fabs(delay.left[480] - 0.5f) < 1.0e-3f && std::fabs(delay.left[960] - 0.25f) < 1.0e-3f &&
           delay.rms(481, 959) < 1.0e-4f);
      AudioRig feedback("multitapdelay",
                        { { "delay1", 10.0f }, { "gain1", 1.0f }, { "feedback1", 1.0f }, { "pan1", 0.0f }, { "gain2", 0.0f }, { "gain3", 0.0f } });
      feedback.run(48000, { 1.0f });
      TEST("Multitap: feedback repeats and stays bounded", std::fabs(feedback.left[960]) > 0.9f && feedback.finite());
   }

   void testMultibandCompressor()
   {
      TEST("Multiband: splits are log spaced up to the high split",
           std::fabs(MultibandCompressorModuleAdapter::splitFrequency(100.0f, 1600.0f, 4, 3) - 1600.0f) < 0.1f &&
           std::fabs(MultibandCompressorModuleAdapter::splitFrequency(100.0f, 1600.0f, 4, 1) - 400.0f) < 0.1f);
      const auto quiet = sine(9600, 440.0f, 0.02f);
      AudioRig bypass("multibandcompressor", { { "mix", 0.0f } });
      bypass.run(9600, quiet);
      TEST("Multiband: dry is the input", std::fabs(bypass.left[5000] - quiet[5000]) < 1.0e-6f);
      AudioRig wet("multibandcompressor");
      wet.run(9600, quiet);
      TEST("Multiband: brings a quiet signal up", wet.rms(4800, 9600) > 0.05f && wet.finite());
      AudioRig loud("multibandcompressor", { { "maxband", 1.0f } });
      loud.run(9600, sine(9600, 440.0f, 1.0f));
      // Each band is normalised on its own, so neighbouring bands can add up to about twice.
      TEST("Multiband: a full-scale signal stays bounded",
           loud.rms(4800, 9600) > 0.4f && loud.rms(4800, 9600) < 2.0f && loud.finite());
   }

   void testDrumSynth()
   {
      TEST("Drum envelope rises over 1 ms and ends at its decay",
           DrumSynthModuleAdapter::envelope(0.001f, 100.0f) > 0.99f && DrumSynthModuleAdapter::envelope(0.2f, 100.0f) == 0.0f);
      bool allSound = true;
      bool allDecay = true;
      for (int pad = 0; pad < 8; ++pad)
      {
         AudioRig drum("drumsynth");
         drum.run(48000, {}, { key(0.0, pad) });
         allSound = allSound && drum.rms(0, 960) > 0.005f && drum.finite();
         allDecay = allDecay && drum.rms(40000, 48000) < 1.0e-4f;
      }
      TEST("Drum synth: every default pad sounds", allSound);
      TEST("Drum synth: hits die away", allDecay);
      AudioRig outside("drumsynth");
      outside.run(4800, {}, { key(0.0, 60) });
      TEST("Drum synth: notes beyond the pads are ignored", outside.rms(0, 4800) == 0.0f);
   }

   void testSingleOscillator()
   {
      AudioRig synth("singleoscillator", { { "osc", 0.0f } });
      synth.run(48000, {}, { key(0.0, 69) });
      TEST("Single oscillator plays the note's pitch",
           std::abs(risingCrossings(synth.left, 0, 48000) - 440) <= 2 && synth.rms(4800, 48000) > 0.03f);
      synth.run(4800, {}, { key(0.0, 69, 0.0f) });
      TEST("Single oscillator releases", synth.rms(2400, 4800) < 1.0e-3f);

      AudioRig wide("singleoscillator", { { "unison", 3.0f }, { "detune", 0.01f }, { "width", 1.0f } });
      wide.run(9600, {}, { key(0.0, 57) });
      float difference = 0.0f;
      for (size_t i = 0; i < wide.left.size(); ++i)
         difference += std::fabs(wide.left[i] - wide.right[i]);
      TEST("Single oscillator unison spreads in stereo", difference > 1.0f && wide.finite());

      bool finite = true;
      for (int wave = 0; wave < 6; ++wave)
      {
         AudioRig voice("singleoscillator",
                        { { "osc", static_cast<float>(wave) }, { "syncmode", 1.0f }, { "syncratio", 2.5f }, { "shuffle", 0.4f }, { "soften", 0.2f }, { "pw", 0.2f }, { "fmax", 2000.0f }, { "q", 10.0f } });
         voice.run(9600, {}, { key(0.0, 48) });
         finite = finite && voice.finite() && voice.rms(0, 9600) > 0.001f;
      }
      TEST("Single oscillator: every wave sounds with sync, shuffle and filter", finite);
   }
}

void test_catalog_wave5_audio()
{
   printf("\n--- Catalog wave 5: audio modules ---\n");
   testMultitapDelay();
   testMultibandCompressor();
   testDrumSynth();
   testSingleOscillator();
}

namespace
{
   void testChordNames()
   {
      auto name = [](std::vector<int> pitches, int mode = 0)
      {
         return ChordDisplayerModuleAdapter::chordName(pitches.data(), static_cast<int>(pitches.size()), 0, mode);
      };
      TEST("Chord names a major triad with its degree", name({ 60, 64, 67 }) == "C (I)");
      TEST("Chord names every reading of a minor seventh", name({ 57, 60, 64, 67 }) == "Am7 (VI); C6 (3inv) (I)");
      TEST("Chord names an inversion", name({ 64, 67, 72 }) == "C (1inv) (I)");
      TEST("Chord needs three notes", name({ 60, 67 }) == "None");
      TEST("Chord admits defeat on a cluster", name({ 60, 61, 62 }) == "Unknown");
   }

   /** Runs `graph` through the engine for `blocks` blocks of 128 frames. */
   void render(AudioGraphEngine& engine, const AudioGraphSnapshot& graph, int blocks)
   {
      std::vector<float> left(128);
      std::vector<float> right(128);
      float* output[2] = { left.data(), right.data() };
      for (int block = 0; block < blocks; ++block)
         engine.processBlock(graph, output, 2, 128, kRate);
   }

   void testEngineTaps()
   {
      AudioGraphSnapshot graph;
      graph.transportPlaying = true;
      graph.transportBPM = 120.0f;
      appendAudioGraphNode(graph, 1, "noise", true, {}, {});
      appendAudioGraphNode(graph, 2, "waveformviewer", true, { { "freq", 480.0f } }, {});
      appendAudioGraphNode(graph, 3, "output", true, {}, {});
      graph.connections.push_back({ 1, 0, 2, 0 });
      graph.connections.push_back({ 2, 0, 3, 0 });
      compileAudioProcessPlan(graph, graph.processPlan);
      AudioGraphEngine engine;
      engine.prepareForBlock(512, 128, 32);
      engine.prepareRuntimeStates(graph);
      render(engine, graph, 32);

      const ModuleTap* tap = engine.tapBus() ? findTap(*engine.tapBus(), 2) : nullptr;
      TEST("An audio tap counts the frames it was given", tap && tap->frames == 32u * 128u);
      float newest[256] = {};
      if (tap)
         copyTap(*tap, 0, newest, 256);
      float peak = 0.0f;
      for (const float sample : newest)
         peak = std::max(peak, std::fabs(sample));
      TEST("An audio tap holds the module's output", peak > 0.01f);
      float period = 0.0f;
      if (tap)
         std::memcpy(&period, tap->data, sizeof(period));
      TEST("The waveform viewer publishes its trigger period", std::fabs(period - 200.0f) < 0.5f);

      auto panel = [](const char* type, int id)
      {
         return ModuleFactory::instance().createModule(type, id);
      };
      if (tap)
      {
         auto viewer = panel("waveformviewer", 2);
         viewer->absorbTap(*tap);
         const float* window = static_cast<WaveformViewerModule*>(viewer.get())->window();
         float drawn = 0.0f;
         for (int i = 0; i < AudioAnalysis::kFftSize; ++i)
            drawn = std::max(drawn, std::fabs(window[i]));
         TEST("The waveform panel fills its window from the tap", drawn > 0.01f && drawn <= 1.0f);

         auto meter = panel("audiometer", 3);
         meter->absorbTap(*tap);
         TEST("The meter panel reads a level", static_cast<AudioMeterModule*>(meter.get())->level(0) > 0.1f);

         RecordingRenderer renderer;
         bool drew = true;
         for (const char* type : { "audiometer", "waveformviewer", "spectraldisplay", "lissajous" })
         {
            auto module = panel(type, 4);
            module->absorbTap(*tap);
            const size_t before = renderer.calls.size();
            module->render(renderer, 0.0f, 0.0f, 1.0f);
            drew = drew && renderer.calls.size() > before;
         }
         TEST("Every audio visualizer draws", drew);
      }
   }

   void testNoteTaps()
   {
      Rig chords("chorddisplayer");
      chords.run(0.5, { key(0.0, 60), key(0.0, 64), key(0.0, 67) });
      uint8_t data[kTapDataBytes] = {};
      chords.adapter.writeTapData(chords.runtimePtr(), chords.paramsPtr(), data);
      ModuleTap tap;
      std::memcpy(tap.data, data, sizeof(data));
      auto panel = ModuleFactory::instance().createModule("chorddisplayer", 1);
      panel->absorbTap(tap);
      auto* displayer = static_cast<ChordDisplayerModule*>(panel.get());
      TEST("The chord panel names the held notes", displayer->chord().rfind("C (", 0) == 0);
      panel->absorbTap(ModuleTap{});
      TEST("The chord panel empties with its tap", displayer->chord().empty());

      Rig keyboard("keyboarddisplay");
      const auto passed = keyboard.run(1.0, { key(0.0, 48), key(0.5, 48, 0.0f) });
      TEST("The keyboard display passes notes through", passed.size() == 2 && balanced(passed));
      ModuleTap keys;
      writeTapNote(keys, 48, 0.8f, true);
      auto keyPanel = ModuleFactory::instance().createModule("keyboarddisplay", 2);
      keyPanel->absorbTap(keys);
      auto* display = static_cast<KeyboardDisplayModule*>(keyPanel.get());
      TEST("The keyboard panel lights the held key", display->lit(48) && !display->lit(50));
      RecordingRenderer renderer;
      keyPanel->render(renderer, 0.0f, 0.0f, 1.0f);
      panel->render(renderer, 0.0f, 0.0f, 1.0f);
      TEST("The note visualizers draw", !renderer.calls.empty());
   }
}

void test_catalog_wave5_visualizers()
{
   printf("\n--- Catalog wave 5: visualizers ---\n");
   bool all = true;
   for (const char* type : { "audiometer", "waveformviewer", "spectraldisplay", "lissajous", "keyboarddisplay", "chorddisplayer" })
   {
      const auto* adapter = WasmModuleAdapterRegistry::instance().find(type);
      all = all && adapter && adapter->tapKind() != WasmTapKind::None;
   }
   TEST("Wave 5 visualizers are registered with taps", all);
   testChordNames();
   testEngineTaps();
   testNoteTaps();
}

namespace
{
   void testDesktopImport()
   {
      // Desktop type name, then the WASM type it must load as.
      const std::vector<std::pair<const char*, const char*>> types = {
         { "euclideansequencer", "euclideansequencer" }, { "circlesequencer", "circlesequencer" }, { "polyrhythms", "polyrhythms" }, { "notelooper", "notelooper" }, { "m185sequencer", "m185sequencer" }, { "slidersequencer", "slidersequencer" }, { "playsequencer", "playsequencer" }, { "notehumanizer", "notehumanizer" }, { "notedelayer", "notedelayer" }, { "notelatch", "notelatch" }, { "notestrummer", "notestrummer" }, { "velocityscaler", "velocityscaler" }, { "unstablepitch", "unstablepitch" }, { "multitapdelay", "multitapdelay" }, { "multiband", "multibandcompressor" }, { "drumsynth", "drumsynth" }, { "oscillator", "singleoscillator" }, { "audiometer", "audiometer" }, { "waveformviewer", "waveformviewer" }, { "spectrum", "spectraldisplay" }, { "lissajous", "lissajous" }, { "keyboarddisplay", "keyboarddisplay" }, { "chorddisplayer", "chorddisplayer" }, { "snapshots", "snapshots" }, { "macroslider", "macro" }
      };
      std::string layout = R"({ "modules": [)";
      for (size_t i = 0; i < types.size(); ++i)
      {
         layout += std::string(i ? "," : "") + R"({ "name": "m)" + std::to_string(i) + R"(", "type": ")" + types[i].first +
                   R"(", "position": [)" + std::to_string(i * 200) + R"(, 0], "shortnotes": true, "voicelimit": -1 })";
      }
      layout += "] }";
      ModuleCanvas::StateSnapshot snapshot;
      DesktopImportReport report;
      std::string error;
      const bool imported = importDesktopSavestate(reinterpret_cast<const uint8_t*>(layout.data()), layout.size(), snapshot,
                                                   report, error);
      TEST("Wave 5 desktop layout imports without placeholders", imported && report.placeholders == 0);
      size_t found = 0;
      bool shortNotes = false;
      for (const auto& wanted : types)
      {
         for (const auto& module : snapshot.modules)
         {
            if (module.type == wanted.second)
            {
               ++found;
               shortNotes = shortNotes || (module.type == "euclideansequencer" && module.controls.count("shortnotes") &&
                                           module.controls.at("shortnotes") == 1.0f);
               break;
            }
         }
      }
      TEST("Every wave 5 desktop type has its WASM module", found == types.size());
      TEST("A desktop checkbox in the layout is imported", shortNotes);

      // As example__dj_turntables.bsk has it.
      const std::string macro = R"({ "modules": [
         { "name": "macroslider", "type": "macroslider", "position": [0, 0], "num_mappings": 4,
           "mappings": [{ "target": "gain2~gain" }, { "target": "" }, { "target": "gain2~nope" }, { "target": "gone~gain" }, 7] },
         { "name": "gain2", "type": "gain", "position": [200, 0] } ] })";
      TEST("A macro slider imports", importDesktopSavestate(reinterpret_cast<const uint8_t*>(macro.data()), macro.size(),
                                                            snapshot, report, error));
      ModuleCanvas canvas;
      canvas.applyStateSnapshot(snapshot);
      const auto mods = canvas.modulationsOf(canvas.findFirstModuleOfType("gain"), "gain");
      TEST("Its mappings become cables from the first knob",
           mods.size() == 1 && mods[0].sourcePort == 0 && mods[0].depth == 1.0f && !mods[0].bipolar && report.droppedTargets == 2);
   }
}

void test_catalog_wave5_import()
{
   printf("\n--- Catalog wave 5: desktop import ---\n");
   testDesktopImport();
}
