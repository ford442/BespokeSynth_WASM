// Snapshots, morphs and macros (#173): recall timing, log-space morphs, choices that switch, the XY
// pad, who wins against the user, stepping by cables and notes, deleted modules, undo, patch state,
// and an export identical to live playback while a morph runs.
#include "test_common.h"

#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/OfflineRender.h"
#include "BespokeWasm/WasmPatchState.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace bespoke::wasm;

namespace
{
   constexpr int kRate = 48000;
   constexpr int kBlock = 128;
   constexpr int kFramesPerBeat = kRate / 2; // 120 BPM

   /** A canvas and a live engine, wired as the runtime wires them. */
   struct Rig
   {
      ModuleCanvas canvas;
      AudioGraphEngine engine;
      std::vector<float> left;
      int snapshots = -1;

      Rig()
      {
         engine.prepareForBlock(kBlock, 16, 4);
         engine.resetClock();
         canvas.setSnapshotListener([this](const AudioGraphSnapshot& graph)
                                    {
                                       engine.prepareRuntimeStates(graph);
                                    });
         canvas.setParamSink([this](const ParamChange& change)
                             {
                                return engine.queueParamChange(change);
                             });
         canvas.setTransportBPM(120.0f);
      }

      /** Back to beat 0 with fresh module state, as the host does it. */
      void rewind()
      {
         engine.resetClock();
         engine.prepareRuntimeStates(*canvas.getAudioGraphSnapshot());
      }

      int add(const char* type) { return canvas.createModule(type, 0.0f, 0.0f); }
      void set(int id, const char* control, float value) { canvas.setModuleControlValue(id, control, value); }

      /** oscillator (a 20 Hz square: |sample| is the gain) -> gain -> output, and a snapshots module. */
      void gainChain(int& osc, int& gain)
      {
         osc = add("oscillator");
         set(osc, "waveform", 2.0f);
         set(osc, "frequency", 20.0f);
         set(osc, "volume", 1.0f);
         gain = add("gain");
         const int output = add("output");
         set(output, "limit", 0.0f);
         set(output, "dcblock", 0.0f);
         canvas.connectModules(osc, 0, gain, 0);
         canvas.connectModules(gain, 0, output, 0);
         snapshots = add("snapshots");
      }

      void run(int frames, int block = kBlock)
      {
         float l[kBlock], r[kBlock];
         float* outputs[2] = { l, r };
         const auto graph = canvas.getAudioGraphSnapshot();
         while (frames > 0)
         {
            const int n = std::min(frames, block);
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(*graph, outputs, 2, n, static_cast<float>(kRate));
            gAudioCallbackActive.store(false, std::memory_order_release);
            left.insert(left.end(), l, l + n);
            frames -= n;
         }
      }

      float live(int id, const char* control) const
      {
         float value = NAN;
         const auto* adapter = WasmModuleAdapterRegistry::instance().find(canvas.getModule(id)->getType());
         engine.liveParamValue(*canvas.getAudioGraphSnapshot(), id, findParam(adapter->paramTable(), control)->id, value);
         return value;
      }
      float shown(int id, const char* control) const
      {
         float value = NAN;
         canvas.getModuleControlValue(id, control, value);
         return value;
      }
   };

   std::string readTestFile(const char* path)
   {
      std::ifstream file(path, std::ios::binary);
      return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
   }

   bool near(float a, float b, float tolerance)
   {
      return std::fabs(a - b) <= tolerance;
   }

   void testRecallTiming()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      rig.set(gain, "gain", 0.25f);
      TEST("A capture reads the canvas's controls", rig.canvas.captureScene(rig.snapshots, 0) > 5);
      rig.set(gain, "gain", 1.0f);
      rig.canvas.captureScene(rig.snapshots, 1);
      TEST("A stopped recall sets the control at once",
           rig.canvas.recallScene(rig.snapshots, 0) && rig.shown(gain, "gain") == 0.25f);

      rig.set(rig.snapshots, "quantize", 2.0f); // Bar
      rig.canvas.setTransportPlaying(true);
      rig.run(kFramesPerBeat + 700);
      TEST("The sound follows it from the first frame", near(std::fabs(rig.left[600]), 0.25f, 1e-4f));
      const uint64_t publishes = rig.canvas.stats().publishCount;
      rig.canvas.recallScene(rig.snapshots, 1);
      TEST("A recall is one parameter change, not a republish", rig.canvas.stats().publishCount == publishes);
      rig.run(5 * kFramesPerBeat - static_cast<int>(rig.left.size()));
      const size_t bar = static_cast<size_t>(4 * kFramesPerBeat);
      // The square flips every 1200 frames, on multiples of it: look just inside the half periods.
      TEST("Quantized to the bar, nothing moves before it", near(std::fabs(rig.left[bar - 20]), 0.25f, 1e-4f));
      const float atOne = std::fabs(rig.left[bar + 480]);
      const float done = std::fabs(rig.left[bar + 1300]);
      printf("  bar recall: %.3f before, %.3f 10 ms in, %.3f at 27 ms\n", std::fabs(rig.left[bar - 20]), atOne, done);
      TEST("It starts on the bar line and glides 20 ms at least", near(atOne, 0.625f, 0.02f) && near(done, 1.0f, 1e-4f));

      rig.set(rig.snapshots, "quantize", 1.0f); // Beat
      rig.run(1000);
      rig.canvas.recallScene(rig.snapshots, 0);
      rig.run(6 * kFramesPerBeat + 2000 - static_cast<int>(rig.left.size()));
      const size_t beat = static_cast<size_t>(6 * kFramesPerBeat);
      TEST("Quantized to the beat, it goes on the next beat",
           near(std::fabs(rig.left[beat - 20]), 1.0f, 1e-4f) && near(std::fabs(rig.left[beat + 1300]), 0.25f, 1e-4f));

      rig.canvas.setTransportPlaying(false);
      rig.run(256);
      TEST("A stop leaves the recalled values: the recall was an edit", rig.live(gain, "gain") == 0.25f);
   }

   void testMorph()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int filter = rig.add("filter");
      const int distortion = rig.add("distortion");
      rig.set(gain, "gain", 0.0f);
      rig.set(filter, "cutoff", 100.0f);
      rig.set(filter, "type", 0.0f);
      rig.canvas.captureScene(rig.snapshots, 0);
      rig.set(gain, "gain", 1.0f);
      rig.set(filter, "cutoff", 10000.0f);
      rig.set(filter, "type", 2.0f);
      rig.canvas.captureScene(rig.snapshots, 1);
      const auto info = rig.canvas.sceneInfo(rig.snapshots);
      TEST("A control that needs a rebuild is left out, and the panel can say so",
           info.leftOut.size() == 1 && info.store.slots[1].values.at(distortion).count("oversample") == 0);
      rig.canvas.recallScene(rig.snapshots, 0);
      rig.set(rig.snapshots, "units", 1.0f);
      rig.set(rig.snapshots, "beats", 4.0f);
      rig.set(rig.snapshots, "switchat", 0.5f);
      rig.canvas.setTransportPlaying(true);
      rig.run(kBlock);
      rig.canvas.recallScene(rig.snapshots, 1);
      rig.run(kFramesPerBeat);
      const float quarter = rig.live(filter, "cutoff");
      rig.run(kFramesPerBeat - 256);
      TEST("A choice waits for its switch point", rig.live(filter, "type") == 0.0f);
      rig.run(384);
      printf("  4-beat morph: cutoff %.0f Hz at a quarter, %.0f Hz halfway, gain %.3f\n", quarter, rig.live(filter, "cutoff"),
             rig.live(gain, "gain"));
      // A quarter of the way from 100 to 10000 in octaves is 316, not 2575.
      TEST("Frequencies morph in log space", near(quarter, 316.0f, 4.0f) && near(rig.live(filter, "cutoff"), 1000.0f, 15.0f));
      TEST("Levels morph linearly", near(rig.live(gain, "gain"), 0.5f, 0.002f));
      TEST("The choice has switched halfway", rig.live(filter, "type") == 2.0f);
      rig.run(2 * kFramesPerBeat + 256);
      TEST("A morph lands on the slot's exact values",
           rig.live(filter, "cutoff") == 10000.0f && rig.live(gain, "gain") == 1.0f);

      // Per sample: the largest step of a rising square's top is the ramp's own slope.
      float worst = 0.0f;
      for (size_t i = 1300; i < 90000; ++i)
      {
         const float step = std::fabs(rig.left[i]) - std::fabs(rig.left[i - 1]);
         if (i % 1200 > 4 && i % 1200 < 1196)
            worst = std::max(worst, std::fabs(step));
      }
      TEST("Nothing steps while it morphs", worst < 1.0e-4f);
   }

   void testUserWins()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int filter = rig.add("filter");
      rig.set(gain, "gain", 0.0f);
      rig.set(filter, "cutoff", 100.0f);
      rig.canvas.captureScene(rig.snapshots, 0);
      rig.set(gain, "gain", 1.0f);
      rig.set(filter, "cutoff", 10000.0f);
      rig.canvas.captureScene(rig.snapshots, 1);
      rig.canvas.recallScene(rig.snapshots, 0);
      rig.set(rig.snapshots, "units", 1.0f);
      rig.canvas.setTransportPlaying(true);
      rig.run(kBlock);
      rig.canvas.recallScene(rig.snapshots, 1);
      rig.run(kFramesPerBeat);
      rig.set(gain, "gain", 0.1f);
      rig.run(4 * kFramesPerBeat);
      TEST("A control grabbed in a morph is the user's; the rest carries on",
           near(rig.live(gain, "gain"), 0.1f, 1e-4f) && rig.live(filter, "cutoff") == 10000.0f);
      rig.canvas.recallScene(rig.snapshots, 1);
      rig.run(5 * kFramesPerBeat);
      TEST("The next recall takes it back", rig.live(gain, "gain") == 1.0f);

      // A click waiting for its bar does not undo what the user does meanwhile.
      rig.set(rig.snapshots, "quantize", 2.0f);
      rig.set(rig.snapshots, "beats", 0.0f);
      rig.canvas.recallScene(rig.snapshots, 0);
      rig.run(kBlock);
      rig.set(gain, "gain", 0.7f);
      rig.run(8 * kFramesPerBeat);
      TEST("Nor does a recall that was already waiting",
           near(rig.live(gain, "gain"), 0.7f, 1e-3f) && rig.live(filter, "cutoff") == 100.0f);

      // A cable edit republishes the graph in the middle of a morph: it carries on.
      rig.set(rig.snapshots, "quantize", 0.0f);
      rig.set(rig.snapshots, "beats", 4.0f);
      rig.canvas.recallScene(rig.snapshots, 1);
      rig.run(2 * kFramesPerBeat);
      const float before = rig.live(filter, "cutoff");
      rig.add("lfo");
      rig.run(kBlock);
      const float after = rig.live(filter, "cutoff");
      TEST("A republish does not disturb a morph", before > 900.0f && before < 1100.0f && after > before && after < before * 1.01f);
   }

   void testSteppingByCable()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int divider = rig.add("clockdivider");
      rig.set(divider, "divide", 16.0f); // a pulse a bar
      rig.canvas.connectModules(1, 0, divider, 0);
      rig.canvas.connectModules(divider, 0, rig.snapshots, 1);
      for (int s = 0; s < 3; ++s)
      {
         rig.set(gain, "gain", 0.2f * static_cast<float>(s + 1));
         rig.canvas.captureScene(rig.snapshots, s == 2 ? 5 : s); // 3 and 4 stay empty
      }
      rig.set(gain, "gain", 0.9f);
      rig.canvas.clearUndoHistory();
      rig.canvas.setTransportPlaying(true);
      rig.run(17 * kFramesPerBeat);
      auto level = [&rig](int beat)
      {
         return std::fabs(rig.left[static_cast<size_t>(beat * kFramesPerBeat + 1300)]);
      };
      TEST("Pulses step through the filled slots, one a bar, and around",
           near(level(0), 0.2f, 1e-3f) && near(level(4), 0.4f, 1e-3f) && near(level(8), 0.6f, 1e-3f) &&
           near(level(12), 0.2f, 1e-3f) && near(level(16), 0.4f, 1e-3f));
      TEST("Each changes on the bar line", near(std::fabs(rig.left[static_cast<size_t>(8 * kFramesPerBeat - 20)]), 0.4f, 1e-3f));
      TEST("The patch's own value is untouched", rig.shown(gain, "gain") == 0.9f && rig.canvas.undoDepth() == 0);

      const std::vector<float> first = rig.left;
      rig.canvas.setTransportPlaying(false);
      rig.run(kBlock);
      TEST("A stop gives the control its own value back", rig.live(gain, "gain") == 0.9f);
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      rig.left.clear();
      rig.run(9 * kFramesPerBeat);
      TEST("Playing again starts from the first slot", near(level(0), 0.2f, 1e-3f) && near(level(4), 0.4f, 1e-3f));

      // The same from the keyboard: the module listens when told to and has no Note cable.
      Rig keys;
      keys.gainChain(osc, gain);
      keys.set(gain, "gain", 0.2f);
      keys.canvas.captureScene(keys.snapshots, 0);
      keys.set(gain, "gain", 0.8f);
      keys.canvas.captureScene(keys.snapshots, 3);
      keys.canvas.recallScene(keys.snapshots, 0);
      keys.canvas.setTransportPlaying(true);
      keys.run(kBlock);
      AudioGraphEngine::NoteMessage note;
      note.pitch = 39;
      note.velocity = 1.0f;
      note.isNoteOn = true;
      keys.engine.queueNote(note);
      keys.run(2400);
      TEST("Keys do nothing while MIDI recall is off", near(keys.live(gain, "gain"), 0.2f, 1e-4f));
      keys.set(keys.snapshots, "midi", 1.0f);
      keys.run(kBlock);
      keys.engine.queueNote(note);
      keys.run(2400);
      TEST("Note 36 + 3 recalls slot 4", near(keys.live(gain, "gain"), 0.8f, 1e-4f));
   }

   void testPad()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int filter = rig.add("filter");
      const float gains[4] = { 0.0f, 1.0f, 0.5f, 0.5f };
      const float cutoffs[4] = { 100.0f, 100.0f, 10000.0f, 10000.0f };
      for (int c = 0; c < 4; ++c)
      {
         rig.set(gain, "gain", gains[c]);
         rig.set(filter, "cutoff", cutoffs[c]);
         rig.canvas.captureScene(rig.snapshots, c);
      }
      rig.set(gain, "gain", 0.33f);
      rig.set(rig.snapshots, "x", 0.25f);
      rig.set(rig.snapshots, "y", 0.0f);
      rig.set(rig.snapshots, "pad", 1.0f);
      rig.canvas.setTransportPlaying(true);
      rig.run(kBlock);
      TEST("The pad applies from the first frame", near(std::fabs(rig.left[20]), 0.25f, 1e-3f));
      rig.set(rig.snapshots, "y", 0.5f);
      rig.run(kFramesPerBeat);
      TEST("Four slots blend by position, frequencies in log space",
           near(rig.live(gain, "gain"), 0.375f, 2e-3f) && near(rig.live(filter, "cutoff"), 1000.0f, 5.0f));

      const int lfo = rig.add("lfo");
      rig.set(lfo, "rate", 5.0f);
      rig.set(lfo, "depth", 1.0f);
      TEST("x takes a modulation cable", rig.canvas.connectModulation(lfo, 0, rig.snapshots, "x", 0.25f));
      float low = 1.0f, high = 0.0f;
      for (int i = 0; i < 200; ++i)
      {
         rig.run(kBlock);
         low = std::min(low, rig.live(gain, "gain"));
         high = std::max(high, rig.live(gain, "gain"));
      }
      printf("  pad under an LFO: gain %.3f to %.3f\n", low, high);
      TEST("The LFO moves the blend", low < 0.27f && high > 0.48f);
      rig.set(rig.snapshots, "pad", 0.0f);
      rig.run(4800);
      TEST("Off, the controls go back to their own values", near(rig.live(gain, "gain"), 0.33f, 1e-4f));
      rig.set(rig.snapshots, "pad", 1.0f);
      rig.run(4800);
      rig.canvas.recallScene(rig.snapshots, 1);
      rig.run(4800);
      TEST("A recalled slot takes over from the pad", rig.shown(rig.snapshots, "pad") == 0.0f && rig.live(gain, "gain") == 1.0f);
   }

   void testDeletedModulesAndUndo()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      rig.set(gain, "gain", 0.25f);
      rig.set(osc, "frequency", 50.0f);
      const int depth = rig.canvas.undoDepth();
      rig.canvas.captureScene(rig.snapshots, 2);
      TEST("A capture is one undo step", rig.canvas.undoDepth() == depth + 1);
      rig.canvas.undo();
      TEST("Undo empties the slot", !rig.canvas.sceneInfo(rig.snapshots).store.slots[2].filled);
      rig.canvas.redo();
      TEST("Redo fills it", rig.canvas.sceneInfo(rig.snapshots).store.slots[2].filled);

      rig.set(gain, "gain", 1.0f);
      rig.set(osc, "frequency", 400.0f);
      const int steps = rig.canvas.undoDepth();
      rig.canvas.recallScene(rig.snapshots, 2);
      TEST("A recall of many controls is one undo step", rig.canvas.undoDepth() == steps + 1);
      rig.canvas.undo();
      TEST("Undo puts every control back", rig.shown(gain, "gain") == 1.0f && rig.shown(osc, "frequency") == 400.0f);
      rig.canvas.setTransportPlaying(true);
      rig.run(4800);
      TEST("And the sound", near(rig.live(osc, "frequency"), 400.0f, 0.01f));
      rig.canvas.recallScene(rig.snapshots, 2);
      rig.run(4800);
      rig.canvas.undo();
      rig.run(48000);
      TEST("Also while it plays", near(rig.live(osc, "frequency"), 400.0f, 0.01f) && near(rig.live(gain, "gain"), 1.0f, 1e-3f));

      rig.canvas.deleteModule(gain);
      rig.run(kBlock);
      TEST("A recall skips a deleted module", rig.canvas.recallScene(rig.snapshots, 2));
      rig.run(4800);
      TEST("And sets the rest", rig.live(osc, "frequency") == 50.0f);
      rig.canvas.undo(); // the recall
      rig.canvas.undo(); // the delete
      rig.canvas.recallScene(rig.snapshots, 2);
      rig.run(4800);
      TEST("Undoing the delete brings its values back", rig.live(gain, "gain") == 0.25f);

      rig.canvas.setSceneName(rig.snapshots, 2, "Drop\n");
      rig.canvas.setSceneColor(rig.snapshots, 2, 4);
      rig.canvas.copyScene(rig.snapshots, 2, 7);
      auto info = rig.canvas.sceneInfo(rig.snapshots);
      TEST("Name, colour and copy", info.store.slots[7].filled && info.store.slots[7].name == "Drop" && info.store.slots[7].color == 4);
      rig.canvas.clearScene(rig.snapshots, 2);
      TEST("Clear", !rig.canvas.sceneInfo(rig.snapshots).store.slots[2].filled && !rig.canvas.recallScene(rig.snapshots, 2));
      for (int i = 0; i < 4; ++i)
         rig.canvas.undo();
      info = rig.canvas.sceneInfo(rig.snapshots);
      TEST("Each undoes on its own", info.store.slots[2].filled && info.store.slots[2].name.empty() && !info.store.slots[7].filled);

      rig.canvas.setSceneScope(rig.snapshots, { gain });
      rig.canvas.captureScene(rig.snapshots, 3);
      info = rig.canvas.sceneInfo(rig.snapshots);
      TEST("A capture can be limited to some modules",
           info.store.slots[3].values.size() == 1 && info.store.slots[3].values.count(gain) == 1);
   }

   void testCanvasGestures()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      rig.canvas.getModule(rig.snapshots)->setPosition(100.0f, 100.0f);
      rig.canvas.setSelection({});
      rig.set(gain, "gain", 0.5f);
      const auto& panel = static_cast<const SnapshotsModule&>(*std::as_const(rig.canvas).getModule(rig.snapshots));
      auto findPoint = [&panel](auto hit, float& x, float& y)
      {
         for (y = 100.0f; y < 100.0f + panel.getHeight(); y += 2.0f)
         {
            for (x = 100.0f; x < 100.0f + panel.getWidth(); x += 2.0f)
            {
               if (hit(x, y))
                  return true;
            }
         }
         return false;
      };
      auto click = [&rig](float x, float y, int button = 0)
      {
         rig.canvas.onMouseDown(x + 4.0f, y + 44.0f, button);
         rig.canvas.onMouseUp(x + 4.0f, y + 44.0f, button);
      };
      rig.canvas.setViewTransform(0.0f, 0.0f, 1.0f);
      float x = 0.0f, y = 0.0f;
      TEST("Slot 6 is on the panel", findPoint([&](float a, float b)
                                               {
                                                  return panel.slotAt(a, b) == 5;
                                               },
                                               x, y));
      click(x, y);
      TEST("A click on an empty slot captures", panel.store().slots[5].filled);
      rig.set(gain, "gain", 0.9f);
      click(x, y);
      TEST("A click on a filled one recalls", rig.shown(gain, "gain") == 0.5f);
      rig.set(gain, "gain", 0.75f);
      float bx = 0.0f, by = 0.0f;
      findPoint([&](float a, float b)
                {
                   return panel.storeButtonAt(a, b);
                },
                bx, by);
      click(bx, by);
      click(x, y);
      TEST("After Store it overwrites", panel.store().slots[5].values.at(gain).at("gain") == 0.75f && !panel.isStoring());

      click(x, y, 2);
      const auto items = rig.canvas.contextMenuItems();
      TEST("A right-click offers the slot's edits", !items.empty() && items.front() == "Slot: recall");
      rig.canvas.runContextMenuItem("Slot: rename");
      rig.canvas.onTextInput("Build");
      rig.canvas.onKeyDown(13, 0);
      TEST("Rename in place", panel.store().slots[5].name == "Build");

      rig.canvas.setPinned(gain, "gain", true);
      TEST("A control can be pinned", rig.canvas.isPinned(gain, "gain") && rig.canvas.pins().size() == 1);
      TEST("A control that does not exist cannot", !rig.canvas.setPinned(gain, "nope", true));
      rig.canvas.setPinned(osc, "frequency", true);
      rig.canvas.movePin(1, 0);
      rig.canvas.setPinWide(0, true);
      TEST("Pins can be moved and widened", rig.canvas.pins()[0].moduleId == osc && rig.canvas.pins()[0].wide);
      rig.canvas.undo();
      rig.canvas.undo();
      TEST("Both undo", rig.canvas.pins()[0].moduleId == gain && !rig.canvas.pins()[1].wide);
      rig.canvas.deleteModule(gain);
      TEST("A deleted module's pin is not shown", rig.canvas.pins().size() == 1);
      rig.canvas.undo();
      TEST("And comes back with it", rig.canvas.pins().size() == 2);

      rig.canvas.setLocked(true);
      const int before = rig.canvas.getModuleCount();
      const float cx = rig.canvas.getOffsetX();
      click(x, y);
      rig.canvas.onKeyDown(65, 4);
      rig.canvas.onKeyDown(46, 0);
      rig.canvas.onMouseDown(900.0f, 600.0f, 0);
      rig.canvas.onMouseMove(950.0f, 640.0f, 900.0f, 600.0f);
      rig.canvas.onMouseUp(950.0f, 640.0f, 0);
      TEST("A locked canvas takes no gesture", rig.canvas.getModuleCount() == before && rig.canvas.getOffsetX() == cx);
      rig.canvas.onKeyDown(32, 0);
      TEST("But Space still plays", rig.canvas.isTransportPlaying());
   }

   void testPatchState()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int macro = rig.add("macro");
      rig.canvas.connectModulation(macro, 2, gain, "gain", -0.5f);
      rig.canvas.setModulationCurve(macro, 2, gain, "gain", ModCurve::SCurve);
      rig.canvas.deleteModule(rig.add("lfo")); // a hole in the ids
      rig.set(gain, "gain", 0.123456789f);
      rig.canvas.captureScene(rig.snapshots, 0);
      rig.canvas.setSceneName(rig.snapshots, 0, "Intro \"1\"");
      rig.canvas.setPinned(gain, "gain", true);
      rig.set(gain, "gain", 1.0f);
      const std::string saved = serializePatchState(rig.canvas.createStateSnapshot(), 0);

      ModuleCanvas other;
      other.createModule("oscillator", 0, 0); // so ids differ after the load
      other.createModule("oscillator", 0, 0);
      ModuleCanvas::StateSnapshot state;
      int view = 0;
      std::string error;
      TEST("The patch reads back", deserializePatchState(saved, state, view, error) && other.applyStateSnapshot(state));
      const int snapshots = other.findFirstModuleOfType("snapshots");
      const int newGain = other.findFirstModuleOfType("gain");
      TEST("The loaded modules have new ids", newGain != gain);
      TEST("Slots follow their modules", other.sceneInfo(snapshots).store.slots[0].name == "Intro \"1\"" &&
                                         other.recallScene(snapshots, 0));
      float value = 0.0f;
      other.getModuleControlValue(newGain, "gain", value);
      TEST("A slot's value survives the file exactly", value == 0.123456789f);
      TEST("Pins survive", other.pins().size() == 1 && other.pins()[0].moduleId == newGain);
      const auto mods = other.modulationsOf(newGain, "gain");
      TEST("A cable's curve survives", mods.size() == 1 && mods[0].curve == ModCurve::SCurve && mods[0].depth == -0.5f);
      const auto graph = other.createAudioGraphSnapshot();
      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(graph, wire);
      AudioGraphSnapshot decoded;
      TEST("The slots cross to the worklet", decodeAudioGraphSnapshot(wire.data(), wire.size(), decoded, error) &&
                                             decoded.sceneTargets.size() == graph.sceneTargets.size() &&
                                             decoded.sceneBanks.size() == 1 && decoded.sceneBanks[0].filledSlots == 1u);

      other.setSelection({ snapshots, newGain });
      const auto copies = other.duplicateSelection();
      const auto copied = other.sceneInfo(copies[0]).valid ? copies : std::vector<int>{ copies[1], copies[0] };
      const auto values = other.sceneInfo(copied[0]).store.slots[0].values;
      TEST("A duplicate's slots drive the duplicated modules", values.count(copied[1]) == 1 && values.count(newGain) == 0);

      const char* hostile[] = {
         "", "[]", "{", "{\"slots\":3}", "{\"slots\":[{\"slot\":99,\"values\":{}},{\"slot\":-1},7,{\"slot\":1e300,\"values\":{}}]}",
         "{\"slots\":[{\"slot\":0,\"color\":-9,\"values\":{\"-4\":{\"gain\":1},\"x\":{\"gain\":1},\"3\":7}}],\"scope\":[1e9,\"a\"]}"
      };
      for (const char* text : hostile)
         other.setModuleStringProperty(snapshots, "scenes", text);
      const std::string id = std::to_string(newGain);
      other.setModuleStringProperty(snapshots, "scenes",
                                    "{\"slots\":[{\"slot\":0,\"values\":{\"" + id + "\":{\"gain\":1e38,\"zzz\":1}}}]}");
      other.recallScene(snapshots, 0);
      other.getModuleControlValue(newGain, "gain", value);
      TEST("Hostile slots are clamped and skipped", value <= 2.0f && other.createAudioGraphSnapshot().sceneBanks[0].targets.count == 1);
   }

   void testExportIsLive()
   {
      Rig rig;
      const int notes = rig.add("notesequencer");
      const int synth = rig.add("fmsynth");
      const int filter = rig.add("filter");
      const int gain = rig.add("gain");
      const int output = rig.add("output");
      const int divider = rig.add("clockdivider");
      const int lfo = rig.add("lfo");
      rig.snapshots = rig.add("snapshots");
      rig.canvas.connectModules(notes, 0, synth, 0);
      rig.canvas.connectModules(synth, 0, filter, 0);
      rig.canvas.connectModules(filter, 0, gain, 0);
      rig.canvas.connectModules(gain, 0, output, 0);
      rig.canvas.connectModules(1, 0, divider, 0);
      rig.canvas.connectModules(divider, 0, rig.snapshots, 1);
      rig.canvas.connectModulation(lfo, 0, filter, "cutoff", 0.1f);
      rig.canvas.setTransportBPM(133.0f); // bar lines off the control grid
      rig.set(divider, "divide", 12.0f);
      rig.set(rig.snapshots, "units", 1.0f);
      rig.set(rig.snapshots, "beats", 2.5f);
      rig.set(rig.snapshots, "switchat", 0.4f);
      rig.set(rig.snapshots, "curve", 3.0f);
      const float cutoffs[3] = { 300.0f, 4000.0f, 900.0f };
      for (int s = 0; s < 3; ++s)
      {
         rig.set(filter, "cutoff", cutoffs[s]);
         rig.set(filter, "type", static_cast<float>(s));
         rig.set(gain, "gain", 0.3f + 0.3f * static_cast<float>(s));
         rig.canvas.captureScene(rig.snapshots, s);
      }
      constexpr double kSeconds = 6.0;
      std::vector<float> exported;
      std::string error;
      TEST("The export renders", renderGraphOfflinePcm(rig.canvas.liveAudioGraphSnapshot(), kSeconds, kRate, exported, error));
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      const int frames = static_cast<int>(kSeconds * kRate);
      rig.run(frames);
      float worst = 0.0f, peak = 0.0f;
      for (int i = 0; i < frames; ++i)
      {
         worst = std::max(worst, std::fabs(exported[static_cast<size_t>(2 * i)] - rig.left[static_cast<size_t>(i)]));
         peak = std::max(peak, std::fabs(rig.left[static_cast<size_t>(i)]));
      }
      printf("  export against live over morphs: difference %g, peak %.3f\n", worst, peak);
      TEST("An export of morphing snapshots is what was heard, bit for bit", worst == 0.0f && peak > 0.01f);

      Rig odd;
      ModuleCanvas::StateSnapshot state = rig.canvas.createStateSnapshot();
      state.transportPlaying = false;
      odd.canvas.applyStateSnapshot(state);
      odd.canvas.setTransportPlaying(true);
      odd.rewind();
      odd.run(frames, 100); // a host block that is not the control grid
      float drift = 0.0f;
      for (int i = 0; i < frames; ++i)
         drift = std::max(drift, std::fabs(odd.left[static_cast<size_t>(i)] - rig.left[static_cast<size_t>(i)]));
      printf("  100-frame host blocks: difference %g\n", drift);
      TEST("Host block size does not matter", drift < 1.0e-4f);
   }

   /** The "Intro, build, drop" demo (scripts/gen_demos.py): four sections from one patch. */
   void testLiveSet()
   {
      const std::string text = readTestFile("/resource/demos/live-set.json");
      Rig rig;
      ModuleCanvas::StateSnapshot state;
      int view = 0;
      std::string error;
      TEST("The live set demo loads", deserializePatchState(text, state, view, error) && rig.canvas.applyStateSnapshot(state));
      TEST("With its pins", rig.canvas.pins().size() == 4);
      const auto banks = rig.canvas.moduleIdsOfType("snapshots");
      TEST("And its slots", banks.size() == 2 && rig.canvas.sceneInfo(banks[0]).store.slots[2].name == "Drop");

      constexpr double kSectionSeconds = 16.0 * 60.0 / 126.0;
      constexpr double kSeconds = 4.0 * kSectionSeconds + 1.0; // round to the intro again
      std::vector<float> exported;
      TEST("It exports", renderGraphOfflinePcm(rig.canvas.liveAudioGraphSnapshot(), kSeconds, kRate, exported, error));
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      const int frames = static_cast<int>(kSeconds * kRate);
      rig.run(frames);
      float worst = 0.0f;
      for (int i = 0; i < frames; ++i)
         worst = std::max(worst, std::fabs(exported[static_cast<size_t>(2 * i)] - rig.left[static_cast<size_t>(i)]));
      TEST("The export is what was played, bit for bit, through every section", worst == 0.0f);

      auto loudness = [&rig](double from, double seconds)
      {
         double sum = 0.0;
         const auto first = static_cast<size_t>(from * kRate);
         const auto count = static_cast<size_t>(seconds * kRate);
         for (size_t i = first; i < first + count; ++i)
            sum += static_cast<double>(rig.left[i]) * rig.left[i];
         return 10.0 * std::log10(sum / static_cast<double>(count) + 1e-12);
      };
      const double intro = loudness(1.0, kSectionSeconds - 1.0);
      const double build = loudness(kSectionSeconds * 1.5, kSectionSeconds * 0.5);
      const double drop = loudness(kSectionSeconds * 2.0, kSectionSeconds);
      const double lastBeat = loudness(kSectionSeconds * 2.0 - 0.2, 0.2);
      const double firstBeat = loudness(kSectionSeconds * 2.0, 0.2);
      printf("  live set: intro %.1f dB, build %.1f dB, drop %.1f dB; the drop's first 0.2 s %.1f after %.1f\n", intro,
             build, drop, firstBeat, lastBeat);
      TEST("It builds, and the drop lands on the bar line", build > intro + 2.0 && drop > build + 1.0 && firstBeat > lastBeat + 2.0);
      float peak = 0.0f;
      for (const float sample : rig.left)
         peak = std::max(peak, std::fabs(sample));
      TEST("Without leaving full scale", peak <= 1.0f);
   }

   void testMacros()
   {
      Rig rig;
      int osc = -1, gain = -1;
      rig.gainChain(osc, gain);
      const int macro = rig.add("macro");
      rig.set(gain, "gain", 0.0f);
      for (int k = 0; k < 8; ++k)
         rig.set(macro, ("macro" + std::to_string(k + 1)).c_str(), 0.0f);
      const auto* adapter = WasmModuleAdapterRegistry::instance().find("gain");
      const ParamDescriptor& param = *findParam(adapter->paramTable(), "gain");
      const float range = param.maxValue - param.minValue;
      const float depth = 1.0f / range; // a turned-up knob is a gain of 1
      TEST("Knob 8 takes a cable", rig.canvas.connectModulation(macro, 7, gain, "gain", depth));
      TEST("A macro cable is one-way", !rig.canvas.modulationsOf(gain, "gain")[0].bipolar);
      rig.canvas.setTransportPlaying(true);
      rig.run(2400);
      TEST("At zero it changes nothing", near(rig.left[2300], 0.0f, 1e-6f));
      auto level = [&rig, macro](float knob)
      {
         rig.set(macro, "macro8", knob);
         rig.run(48000);
         return std::fabs(rig.left[rig.left.size() - 600]);
      };
      TEST("The knob drives the control", near(level(0.5f), 0.5f, 2e-3f) && near(level(1.0f), 1.0f, 2e-3f));
      rig.canvas.setModulationCurve(macro, 7, gain, "gain", ModCurve::Exponential);
      TEST("Each cable has its own curve", near(level(0.5f), 0.125f, 2e-3f) && near(level(1.0f), 1.0f, 2e-3f));
      rig.canvas.undo();
      rig.canvas.undo();
      rig.canvas.undo();
      TEST("Which undoes", rig.canvas.modulationsOf(gain, "gain")[0].curve == ModCurve::Linear);
      rig.set(macro, "macro1", 1.0f);
      TEST("Knobs do not leak into each other", near(level(0.25f), 0.25f, 2e-3f));

      rig.canvas.captureScene(rig.snapshots, 0);
      TEST("Macros are captured", rig.canvas.sceneInfo(rig.snapshots).store.slots[0].values.at(macro).at("macro8") == 0.25f);
      level(0.9f);
      rig.canvas.recallScene(rig.snapshots, 0);
      rig.run(48000);
      TEST("And recalled", near(std::fabs(rig.left[rig.left.size() - 600]), 0.25f, 2e-3f));
      const int second = rig.add("macro");
      TEST("A macro drives a macro", rig.canvas.connectModulation(second, 0, macro, "macro8", 0.5f));
      rig.set(second, "macro1", 1.0f);
      rig.run(48000);
      TEST("And adds up", near(std::fabs(rig.left[rig.left.size() - 600]), 0.75f, 2e-3f));
   }
}

void test_snapshots()
{
   printf("\n=== Snapshots, Morphs and Macros ===\n");
   testRecallTiming();
   testMorph();
   testUserWins();
   testSteppingByCable();
   testPad();
   testDeletedModulesAndUndo();
   testCanvasGestures();
   testPatchState();
   testExportIsLive();
   testLiveSet();
   testMacros();
}
