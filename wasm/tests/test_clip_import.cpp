// MIDI import (#187) on the canvas: the clips of a file become note clip modules and, if wanted, its
// tempo the patch's, in one undo step. Reading the file itself is tests/unit/midiReader.test.ts.
#include "test_common.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
   std::string clipModule(int id, const char* title, const char* clip, const char* type = "noteclip")
   {
      std::string text = "{\"id\":" + std::to_string(id) + ",\"type\":\"" + type + "\",\"title\":\"" + title + "\",\"extras\":{\"clip\":\"";
      for (const char* c = clip; *c; ++c)
         text += *c == '"' ? std::string("\\\"") : std::string(1, *c);
      return text + "\"}}";
   }

   std::string importOf(const std::vector<std::string>& modules)
   {
      std::string text = "{\"modules\":[";
      for (size_t i = 0; i < modules.size(); ++i)
         text += (i ? "," : "") + modules[i];
      return text + "]}";
   }

   const char* const kLead = "{\"length\":8,\"notes\":[[0,0.5,60,0.75],[2.5,1,64,1]]}";
   const char* const kBass = "{\"length\":8,\"notes\":[[0,4,36,0.5]]}";

   bool overlap(const Module& a, const Module& b)
   {
      return a.getX() < b.getX() + b.getWidth() && b.getX() < a.getX() + a.getWidth() &&
             a.getY() < b.getY() + b.getHeight() && b.getY() < a.getY() + a.getHeight();
   }
}

void test_clip_import()
{
   printf("\nMIDI import: clips and tempo in one step...\n");
   ModuleCanvas canvas;
   canvas.createModule("transport", 10.0f, 10.0f);
   canvas.clearUndoHistory();
   canvas.setTransportBPM(120.0f);
   const size_t before = canvas.createStateSnapshot().modules.size();

   const auto ids = canvas.importNoteClips(importOf({ clipModule(1, "Lead", kLead), clipModule(2, "Bass", kBass) }), 400.0f, 300.0f, 93.5f);
   TEST("Every clip becomes a module", ids.size() == 2 && canvas.moduleIdsOfType("noteclip").size() == 2);
   if (ids.size() != 2)
      return;
   TEST("...with its name and notes", std::as_const(canvas).getModule(ids[0])->getTitle() == "Lead" &&
                                      canvas.moduleNoteClip(ids[0])->notes.size() == 2 && canvas.moduleNoteClip(ids[0])->length == 8.0 &&
                                      canvas.moduleNoteClip(ids[1])->notes[0].pitch == 36);
   TEST("...and the engine has them", canvas.getAudioGraphSnapshot()->noteClips.size() == 2);
   TEST("The tempo is the file's", canvas.getTransportBPM() == 93.5f && canvas.getAudioGraphSnapshot()->transportBPM == 93.5f);
   TEST("They are selected", canvas.selection().size() == 2);
   TEST("One undo takes all of it back", canvas.undoDepth() == 1 && canvas.undo() && canvas.getTransportBPM() == 120.0f &&
                                         canvas.createStateSnapshot().modules.size() == before &&
                                         canvas.getAudioGraphSnapshot()->transportBPM == 120.0f);
   TEST("...and one redo brings it back", canvas.redo() && canvas.getTransportBPM() == 93.5f && canvas.moduleNoteClip(ids[0]) &&
                                          canvas.moduleNoteClip(ids[0])->notes.size() == 2);

   canvas.importNoteClips(importOf({ clipModule(1, "Kept tempo", kBass) }), -1.0f, -1.0f, 0.0f);
   TEST("Without a tempo the patch keeps its own", canvas.getTransportBPM() == 93.5f && canvas.moduleIdsOfType("noteclip").size() == 3);

   std::vector<std::string> many;
   for (int i = 0; i < 40; ++i)
      many.push_back(clipModule(i + 1, "Part", kBass));
   ModuleCanvas wide;
   const auto parts = wide.importNoteClips(importOf(many), 400.0f, 300.0f, 0.0f);
   TEST("The number of clips is limited", parts.size() == ModuleCanvas::kMaxImportedClips);
   int overlaps = 0;
   for (size_t a = 0; a < parts.size(); ++a)
   {
      for (size_t b = a + 1; b < parts.size(); ++b)
         overlaps += overlap(*std::as_const(wide).getModule(parts[a]), *std::as_const(wide).getModule(parts[b])) ? 1 : 0;
   }
   TEST("...and none covers another", overlaps == 0);

   const int depth = canvas.undoDepth();
   const auto refused = [&canvas](const std::string& text)
   {
      return canvas.importNoteClips(text, 0.0f, 0.0f, 200.0f).empty();
   };
   TEST("Text that holds no clip changes nothing, the tempo included",
        refused("") && refused("{") && refused("[]") && refused("{\"modules\":[]}") &&
        refused(importOf({ clipModule(1, "Not notes", "{\"notes\":3}") })) &&
        refused(importOf({ clipModule(1, "Not a clip", kLead, "oscillator") })) &&
        canvas.undoDepth() == depth && canvas.getTransportBPM() == 93.5f);
   const auto odd = canvas.importNoteClips(importOf({ clipModule(1, "Odd", "{\"length\":1e99,\"notes\":[[-1,1,60,1],[0,1e300,60,9],[1,1,400,1]]}") }), 1e30f, 0.0f, 1e30f);
   TEST("Impossible notes and tempos are dropped or clamped",
        odd.size() == 1 && noteClipIsNormal(*canvas.moduleNoteClip(odd[0])) && canvas.moduleNoteClip(odd[0])->notes.size() == 1 &&
        canvas.getTransportBPM() <= 400.0f && std::isfinite(std::as_const(canvas).getModule(odd[0])->getX()));
}
