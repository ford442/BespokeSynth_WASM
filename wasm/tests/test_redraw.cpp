// Redraw scheduling: an idle canvas needs no frames, every mutation does, and the edit generation
// moves exactly when the saved patch could have changed.
#include "BespokeWasm/RedrawGovernor.h"
#include "RecordingRenderer.h"
#include "test_common.h"

using namespace bespoke::wasm;

namespace
{
   constexpr int kViewW = 1000;
   constexpr int kViewH = 700;

   void draw(ModuleCanvas& canvas)
   {
      RecordingRenderer recorder;
      canvas.render(recorder, kViewW, kViewH);
   }
}

void test_redraw_governor()
{
   printf("\n=== Redraw scheduling: governor ===\n");
   RedrawGovernor governor;
   TEST("The first frame is always drawn", governor.shouldDraw(false, false, false, 0.0));
   governor.noteDrawn(0.0);
   TEST("A frame after it is not, with nothing dirty", !governor.shouldDraw(false, false, false, 16.7));
   TEST("An idle patch is not drawn however long it sits", !governor.shouldDraw(false, false, false, 60000.0));
   TEST("A dirty canvas is drawn at once", governor.shouldDraw(true, false, false, 16.7));
   TEST("An animation is drawn on every frame", governor.shouldDraw(false, true, false, 16.7));

   // Live content at 30 Hz on a 60 Hz display: every other frame.
   int drawn = 0;
   double t = 0.0;
   for (int frame = 1; frame <= 600; ++frame)
   {
      t = frame * (1000.0 / 60.0);
      if (governor.shouldDraw(false, false, true, t))
      {
         governor.noteDrawn(t);
         ++drawn;
      }
   }
   printf("  600 frames at 60 Hz with live content at 30 Hz drew %d\n", drawn);
   TEST("Live content draws at the live rate, not every frame", drawn >= 295 && drawn <= 305);

   governor.setLiveHz(10.0f);
   drawn = 0;
   for (int frame = 1; frame <= 600; ++frame)
   {
      t += 1000.0 / 60.0;
      if (governor.shouldDraw(false, false, true, t))
      {
         governor.noteDrawn(t);
         ++drawn;
      }
   }
   TEST("A lower live rate draws less", drawn >= 98 && drawn <= 102);
   governor.setLiveHz(-5.0f);
   TEST("The live rate is clamped", governor.liveHz() == RedrawGovernor::kMinLiveHz);

   governor.request();
   TEST("A request forces the next frame even when idle", governor.shouldDraw(false, false, false, t + 1.0));
   governor.noteDrawn(t + 1.0);
   TEST("...and only that one", !governor.shouldDraw(false, false, false, t + 2.0));
}

void test_redraw_canvas_dirty_tracking()
{
   printf("\n=== Redraw scheduling: canvas dirty tracking ===\n");
   ModuleCanvas canvas;
   const int osc = canvas.createModule("oscillator", 100, 100);
   const int out = canvas.createModule("output", 400, 100);
   TEST("A new canvas needs its first frame", canvas.needsRedraw());
   draw(canvas);
   TEST("Nothing changed after the frame: no redraw", !canvas.needsRedraw());
   TEST("Idle with the transport stopped: no live content", !canvas.hasLiveContent());

   // Reads never dirty the canvas.
   const uint64_t generation = canvas.editGeneration();
   float value = 0.0f;
   canvas.getModuleControlValue(osc, "volume", value);
   canvas.createStateSnapshot();
   canvas.isTransportPlaying();
   canvas.getTransportBPM();
   canvas.selection();
   canvas.zOrder();
   canvas.findFirstModuleOfType("output");
   canvas.moduleAtScreen(120.0f, 130.0f);
   canvas.hoverHelpText();
   canvas.lastRenderStats();
   canvas.createAudioGraphSnapshot();
   canvas.copySelectionJson();
   TEST("Getters and snapshots do not request a redraw", !canvas.needsRedraw());
   TEST("Getters and snapshots do not move the edit generation", canvas.editGeneration() == generation);

   canvas.setModuleControlValue(osc, "volume", 0.3f);
   TEST("A control write requests a redraw", canvas.needsRedraw());
   TEST("A control write moves the edit generation", canvas.editGeneration() != generation);
   draw(canvas);
   TEST("Drawing it settles", !canvas.needsRedraw());

   // Automation writes (no undo step) are still edits of the saved patch.
   uint64_t before = canvas.editGeneration();
   canvas.setModuleControlValue(osc, "volume", 0.4f, false);
   TEST("An automation write (no undo) moves the edit generation", canvas.editGeneration() != before);
   draw(canvas);

   before = canvas.editGeneration();
   const int gain = canvas.createModule("gain", 200, 300);
   TEST("Creating a module is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   before = canvas.editGeneration();
   canvas.connectModules(osc, 0, gain, 0);
   TEST("A cable is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   before = canvas.editGeneration();
   canvas.undo();
   TEST("Undo is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   before = canvas.editGeneration();
   canvas.redo();
   TEST("Redo is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   before = canvas.editGeneration();
   canvas.deleteModule(gain);
   TEST("Deleting a module is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);

   before = canvas.editGeneration();
   canvas.setViewTransform(-50.0f, -20.0f, 1.5f);
   TEST("The view transform is saved, so it is an edit", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   canvas.setViewTransform(0.0f, 0.0f, 1.0f);
   draw(canvas);

   // While the view moves, text on the modules is not snapped to device pixels; the frames that
   // follow the last pan or zoom are asked for, so it does not stay that way.
   const auto textMoves = [&canvas]()
   {
      RecordingRenderer recorder;
      recorder.beginFrame(800, 600, 1.0f, 0.0f);
      canvas.render(recorder, 800, 600);
      return recorder.count("moveText") > 0;
   };
   TEST("Text is snapped while the view rests", !textMoves() && !canvas.needsRedraw());
   canvas.zoom(1.1f, 400.0f, 300.0f);
   int movingFrames = 0;
   while (textMoves() && movingFrames < 1000)
      movingFrames += canvas.needsRedraw() ? 1 : 0;
   TEST("A zoom moves text smoothly for a few frames, then snaps it and settles",
        movingFrames == ModuleCanvas::kViewSettleFrames - 1 && !canvas.needsRedraw());
   canvas.pan(3.0f, 0.0f);
   TEST("So does a pan", textMoves() && canvas.needsRedraw());
   canvas.setViewTransform(0.0f, 0.0f, 1.0f);
   draw(canvas);
   while (canvas.needsRedraw())
      draw(canvas);

   before = canvas.editGeneration();
   canvas.setTransportBPM(97.0f);
   TEST("A tempo change is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);
   before = canvas.editGeneration();
   canvas.setModuleTitle(osc, "Lead");
   TEST("A rename is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);

   // A drag across the canvas is a stream of mutations.
   before = canvas.editGeneration();
   canvas.onMouseDown(105.0f, 105.0f + 40.0f, 0, 0);
   canvas.onMouseMove(140.0f, 160.0f + 40.0f, 105.0f, 105.0f + 40.0f);
   canvas.onMouseUp(140.0f, 160.0f + 40.0f, 0);
   TEST("Dragging a module is an edit and a redraw", canvas.editGeneration() != before && canvas.needsRedraw());
   draw(canvas);

   canvas.requestRedraw();
   TEST("An outside request (theme, resize) asks for a frame", canvas.needsRedraw());
   draw(canvas);
   TEST("...once", !canvas.needsRedraw());

   // The renderer asks the canvas for state at the start of a frame: anything that changes in the
   // middle of one is not lost.
   (void)out;
}

void test_redraw_midi_overlay()
{
   printf("\n=== Redraw scheduling: CC badges and MIDI learn ===\n");
   ModuleCanvas canvas;
   const int filter = canvas.createModule("filter", 100, 100);
   TEST("MIDI learn arms", canvas.armMidiLearn(filter, "cutoff"));
   TEST("The CC binds, which draws a badge", canvas.applyMidiCc(0, 74, 0.5f));
   draw(canvas);
   uint64_t generation = canvas.editGeneration();
   draw(canvas);
   TEST("Drawing CC badges asks for no further frame", !canvas.needsRedraw());
   TEST("Drawing CC badges does not move the edit generation", canvas.editGeneration() == generation);

   canvas.armMidiLearn(filter, "resonance");
   draw(canvas);
   generation = canvas.editGeneration();
   draw(canvas);
   TEST("Drawing with MIDI learn armed asks for no further frame", !canvas.needsRedraw());
   TEST("Drawing with MIDI learn armed does not move the edit generation", canvas.editGeneration() == generation);
   canvas.cancelMidiLearn();

   canvas.beginRename(filter);
   draw(canvas);
   generation = canvas.editGeneration();
   draw(canvas);
   TEST("Drawing a text edit asks for no further frame", !canvas.needsRedraw());
   TEST("Drawing a text edit does not move the edit generation", canvas.editGeneration() == generation);

   float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
   TEST("A named control has a box", canvas.controlScreenRect(filter, "cutoff", x, y, w, h) && w > 0.0f && h > 0.0f);
   TEST("A control the module does not show has none", !canvas.controlScreenRect(filter, "nope", x, y, w, h));
   TEST("Looking a control up is a read", !canvas.needsRedraw() && canvas.editGeneration() == generation);
   TEST("An empty name matches no control", !canvas.controlScreenRect(filter, "", x, y, w, h));
   canvas.setModuleMinimized(filter, true);
   TEST("A minimized module shows no control", !canvas.controlScreenRect(filter, "cutoff", x, y, w, h));
}

void test_redraw_tooltip_dwell()
{
   printf("\n=== Redraw scheduling: tooltip dwell ===\n");
   ModuleCanvas canvas;
   const int osc = canvas.createModule("oscillator", 100, 100);
   draw(canvas);
   TEST("Idle before hovering", !canvas.needsRedraw());
   const Module* module = canvas.getModule(osc);
   const float x = module->getX() + 40.0f;
   const float y = module->getY() + 30.0f + 40.0f; // below the title bar of the view
   canvas.onMouseMove(x, y, x - 3.0f, y - 3.0f);
   TEST("Hovering a module asks for a frame", canvas.needsRedraw());
   int frames = 0;
   while (canvas.needsRedraw() && frames < 100)
   {
      draw(canvas);
      ++frames;
   }
   printf("  tooltip dwell settled after %d frames\n", frames);
   TEST("The dwell asks for frames until the tooltip is up, then stops", frames >= 2 && frames <= 25);
   TEST("A resting pointer then needs nothing more", !canvas.needsRedraw());
}

void test_redraw_live_content()
{
   printf("\n=== Redraw scheduling: live content ===\n");
   ModuleCanvas canvas;
   canvas.createModule("output", 400, 100);
   draw(canvas);
   TEST("A stopped transport with a resting meter is not live", !canvas.hasLiveContent());

   canvas.setTransportPlaying(true);
   draw(canvas);
   TEST("Playing with the output meter on screen is live", canvas.hasLiveContent());
   TEST("...but nothing is dirty: it wants the live rate, not every frame", !canvas.needsRedraw());

   // Pan the meter off screen: no frames for something nobody sees.
   canvas.setViewTransform(-5000.0f, -5000.0f, 1.0f);
   draw(canvas);
   TEST("An off-screen meter is not live", !canvas.hasLiveContent());
   canvas.setViewTransform(0.0f, 0.0f, 1.0f);
   draw(canvas);
   TEST("Panning it back makes it live again", canvas.hasLiveContent());

   canvas.setOutputMeter(1.0f, 1.0f);
   canvas.setTransportPlaying(false);
   draw(canvas);
   TEST("A meter still falling after Stop stays live", canvas.hasLiveContent());
   int frames = 0;
   while (canvas.hasLiveContent() && frames < 200)
   {
      canvas.setOutputMeter(0.0f, 0.0f); // what the next drawn frame feeds it
      draw(canvas);
      ++frames;
   }
   printf("  meter at rest %d frames after Stop\n", frames);
   TEST("The meter comes to rest and the canvas goes quiet", frames > 3 && frames < 200 && !canvas.hasLiveContent());
   TEST("...with nothing left to draw", !canvas.needsRedraw());

   // The analyzer is live only while playing.
   canvas.onMouseDown(300.0f, 20.0f, 0, 0);
   canvas.onMouseUp(300.0f, 20.0f, 0);
   draw(canvas);
   TEST("The analyzer alone is not live while stopped", !canvas.hasLiveContent());
   canvas.setTransportPlaying(true);
   TEST("The analyzer is live while playing", canvas.hasLiveContent());
}

void test_sample_rate_follows_device()
{
   printf("\n=== AudioContext lifecycle: samples follow the device rate ===\n");
   // A tone decoded while the device rate was still a guess (no AudioContext before a gesture).
   constexpr int frames = 4410;
   std::vector<float> mono(static_cast<size_t>(frames));
   for (int i = 0; i < frames; ++i)
      mono[static_cast<size_t>(i)] = 0.5f * std::sin(6.28318530718f * 440.0f * static_cast<float>(i) / 44100.0f);
   std::vector<uint8_t> wav;
   std::string error;
   TEST("Encode the tone", encodeWav(mono.data(), frames, 1, 44100, 32, wav, error));

   auto& store = SampleStore::instance();
   const int id = store.loadFromMemory(wav.data(), static_cast<int>(wav.size()), "rate-follow.wav", 44100);
   const SampleBuffer* before = store.findById(id);
   TEST("The tone decoded at the guessed rate", before && before->sampleRate() == 44100 && before->frameCount() == frames);
   const uint32_t generationBefore = store.generationOf(id);
   const std::string hash = before->hash();

   TEST("Converting to the rate it is already at changes nothing", store.convertResidentTo(44100) >= 0 &&
                                                                   store.generationOf(id) == generationBefore);

   const int changed = store.convertResidentTo(48000);
   const SampleBuffer* after = store.findById(id);
   TEST("The device turned out to run at 48 kHz: the sample is converted", changed >= 1 && after && after->sampleRate() == 48000);
   TEST("...to the same length in seconds", after && std::abs(after->frameCount() - 4800) <= 2);
   TEST("...under a new generation, so samplers rebind", store.generationOf(id) != generationBefore);
   TEST("...keeping its id and hash", after && after->id() == id && after->hash() == hash && store.findByHash(hash) == after);

   // The pitch is intact: count zero crossings of the 440 Hz tone over 0.1 s.
   int crossings = 0;
   if (after)
   {
      const float* data = after->channelData(0);
      for (int i = 1; i < after->frameCount(); ++i)
         crossings += (data[i - 1] < 0.0f) != (data[i] < 0.0f) ? 1 : 0;
   }
   printf("  zero crossings in 0.1 s of 440 Hz: %d (expect ~88)\n", crossings);
   TEST("...and the pitch is unchanged", crossings >= 86 && crossings <= 90);
   TEST("Converting again is a no-op", store.convertResidentTo(48000) == 0);
   store.convertResidentTo(44100); // leave the shared store as the other tests expect it
}
