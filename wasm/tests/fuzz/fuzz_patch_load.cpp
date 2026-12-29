// libFuzzer target for everything a user can hand the app as a file.
//
//   fuzz_patch_json  - WASM patch JSON (deserializePatchState), desktop layout JSON (importDesktopLayout) and
//                      the clips of a MIDI import (ModuleCanvas::importNoteClips)
//   fuzz_desktop_bsk - desktop .bsk bytes (importDesktopSavestate: 32/64-bit headers, screenshot, layout)
//
// An input that parses is carried through the rest of the load path so a bad value is caught where it would
// do damage: applied to a canvas (clamping, placeholders), drawn (name-table indexing in module UIs), played
// for one block (DSP set-up from loaded controls), sent through the worklet's wire format, saved again, and
// what was sent and saved must read back. Build with address and undefined-behavior sanitizers (see
// CMakeLists.txt); a trap, a sanitizer report or something the app wrote but cannot read back is a finding.
#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioRtGuard.h"
#include "BespokeWasm/DesktopSavestate.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/WasmPatchState.h"
#include "RecordingRenderer.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace bespoke::wasm;

namespace
{
   constexpr int kBlock = 256;

   [[noreturn]] void finding(const char* what)
   {
      std::fprintf(stderr, "FINDING: %s\n", what);
      std::abort();
   }

   void playOneBlock(ModuleCanvas& canvas)
   {
      canvas.setTransportPlaying(true);
      const auto graph = canvas.getAudioGraphSnapshot();
      if (!graph || !graph->processPlan.valid)
         return;
      AudioGraphSnapshot snapshot = *graph;
      AudioGraphEngine engine;
      engine.prepareForBlock(kBlock, 128, 32);
      engine.prepareRuntimeStates(snapshot);
      std::vector<float> left(kBlock);
      std::vector<float> right(kBlock);
      float* outputs[2] = { left.data(), right.data() };
      gAudioCallbackActive.store(true, std::memory_order_release);
      engine.processBlock(snapshot, outputs, 2, kBlock, 44100.0f);
      gAudioCallbackActive.store(false, std::memory_order_release);
   }

   /** The AudioWorklet's engine refuses what is not well formed, so the app must never send that. */
   void sendToWorklet(ModuleCanvas& canvas)
   {
      const auto graph = canvas.getAudioGraphSnapshot();
      if (!graph)
         return;
      std::vector<uint8_t> bytes;
      std::string error;
      encodeAudioGraphSnapshot(*graph, bytes);
      AudioGraphSnapshot received;
      if (!decodeAudioGraphSnapshot(bytes.data(), bytes.size(), received, error))
         finding("the worklet engine refuses a snapshot the app sends");
      for (const auto& node : graph->nodes)
      {
         NoteClipUpdate update;
         if (encodeNoteClipUpdate(*graph, node.id, bytes) &&
             !decodeNoteClipUpdate(bytes.data(), bytes.size(), update, error))
            finding("the worklet engine refuses a note clip the app sends");
      }
   }

   void carryThrough(const ModuleCanvas::StateSnapshot& snapshot)
   {
      ModuleCanvas canvas;
      if (!canvas.applyStateSnapshot(snapshot))
         return;

      RecordingRenderer renderer;
      canvas.render(renderer, 1280, 720);

      // The piano roll and the accessibility outline read the loaded notes and steps too.
      for (const auto& module : snapshot.modules)
      {
         if (module.type == "noteclip" && canvas.openNoteEditor(module.id))
         {
            canvas.render(renderer, 1280, 720);
            canvas.noteEditorJson();
         }
      }
      canvas.closeNoteEditor();

      playOneBlock(canvas);
      sendToWorklet(canvas);

      // Whatever the app writes, it must be able to read back.
      const std::string saved = serializePatchState(canvas.createStateSnapshot(), 0);
      ModuleCanvas::StateSnapshot reread;
      int viewMode = 0;
      std::string error;
      if (!deserializePatchState(saved, reread, viewMode, error))
         finding("a patch the app saved does not load");
   }
}

#ifdef FUZZ_DESKTOP_BSK
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
   ModuleCanvas::StateSnapshot snapshot;
   DesktopImportReport report;
   std::string error;
   if (importDesktopSavestate(data, size, snapshot, report, error))
      carryThrough(snapshot);
   return 0;
}
#else
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
   const std::string text(reinterpret_cast<const char*>(data), size);

   ModuleCanvas::StateSnapshot snapshot;
   int viewMode = 0;
   std::string error;
   if (deserializePatchState(text, snapshot, viewMode, error))
      carryThrough(snapshot);

   // A desktop layout is the same grammar with a different schema, so the same inputs reach it too.
   ModuleCanvas::StateSnapshot imported;
   DesktopImportReport report;
   if (importDesktopLayout(text, imported, report, error))
      carryThrough(imported);

   // So is what the MIDI import hands the canvas (the .mid bytes are read in src/clips/midiReader.ts,
   // whose own mutation test is tests/unit/midiReader.test.ts).
   ModuleCanvas canvas;
   if (!canvas.importNoteClips(text, 100.0f, 100.0f, static_cast<float>(snapshot.transportBPM)).empty())
      carryThrough(canvas.createStateSnapshot());
   return 0;
}
#endif
