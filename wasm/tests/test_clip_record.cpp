// Recording into note clips (#187): where a note lands, how it ends (loop point, stop, Record off),
// overdub and replace, quantize as an amount, expression in and out, one undo step per take, what is
// heard while recording, the worklet's records, and no stuck note under random recording and editing.
#include "test_common.h"

#include "note_clip_rig.h"

#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioProcessPlan.h"
#include "BespokeWasm/NoteClipTiming.h"
#include "BespokeWasm/OfflineRender.h"
#include "BespokeWasm/WasmPatchState.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using namespace bespoke::wasm;
using namespace note_clip_rig;

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
int bespoke_audio_apply_snapshot(const unsigned char* bytes, int length, int reset);
void bespoke_audio_apply_events(const int* words, int count);
int bespoke_audio_drain_clip_records(int* out, int maxRecords);
void bespoke_audio_process(float* left, float* right, int numFrames, double blockFrame);
}

namespace
{
   constexpr double kFrameBeats = 1.0 / kBeat;

   bool near(double a, double b, double slack = 2.0 * kFrameBeats)
   {
      return std::fabs(a - b) <= slack;
   }

   /** A four-beat clip that plays, through a synth. */
   struct Take : Rig
   {
      std::vector<int> ids;
      int clip = -1;

      explicit Take(std::vector<ClipNote> notes = {}, double length = 4.0)
      {
         ids = chain({ "noteclip", "oscillator", "output" });
         clip = ids[0];
         canvas.setModuleNoteClip(clip, clipOf(length, std::move(notes)));
         canvas.clearUndoHistory();
      }

      void play()
      {
         canvas.setTransportPlaying(true);
         rewind();
      }
      void record(bool on, bool replace = false)
      {
         if (on)
            set(clip, "recordMode", replace ? 1.0f : 0.0f);
         set(clip, "record", on ? 1.0f : 0.0f);
      }
      /** Runs to transport beat `beat`; the next key falls on it. */
      void to(double beat, int block = 128) { run(static_cast<int>(std::lround(beat * kBeat)) - static_cast<int>(left.size()), block); }
      void tap(int pitch, double from, double until, int noteId = 0, NoteExpression expression = {})
      {
         to(from);
         key(pitch, true, noteId, expression);
         to(until);
         key(pitch, false, noteId);
      }
      const NoteClip& notes() const { return *canvas.moduleNoteClip(clip); }
      int count() const { return static_cast<int>(notes().notes.size()); }
   };

   void testWhereNotesLand()
   {
      Take take;
      take.play();
      take.tap(60, 0.5, 0.75);
      take.to(1.0);
      TEST("Nothing is recorded with Record off", take.count() == 0);
      take.record(true);
      TEST("Arming is no undo step", take.canvas.undoDepth() == 0);
      take.tap(62, 1.25, 1.75);
      take.to(2.0);
      const bool one = take.count() == 1 && take.notes().notes[0].pitch == 62;
      TEST("A key is in the clip once it is lifted, where it was played",
           one && near(take.notes().notes[0].start, 1.25) && near(take.notes().notes[0].length, 0.5) &&
           near(take.notes().notes[0].velocity, 0.8, 1e-6) && take.notes().notes[0].expression == -1);
      take.tap(64, 6.5, 6.6); // the second time round
      take.to(7.0);
      TEST("The next pass adds to it", take.count() == 2 && near(take.notes().notes[1].start, 2.5));
      TEST("...and what was recorded plays", take.noteOns > 3);
      take.record(false);
      take.to(7.5);
      take.tap(65, 7.5, 7.75);
      take.to(8.0);
      TEST("Record off ends the take", take.count() == 2);
      TEST("A take is one undo step", take.canvas.undoDepth() == 1 && take.canvas.undo() && take.count() == 0);
      TEST("...that redo brings back", take.canvas.redo() && take.count() == 2);

      // What the clip plays is what was heard: transposed and swung notes are stored as they are written.
      Take moved;
      moved.set(moved.clip, "transpose", 12.0f);
      moved.set(moved.clip, "swing", 1.0f);
      moved.record(true);
      moved.play();
      moved.tap(72, 0.75, 1.0); // the swung second eighth
      moved.to(1.5);
      TEST("Transpose and swing are taken out of what is recorded",
           moved.count() == 1 && moved.notes().notes[0].pitch == 60 && near(moved.notes().notes[0].start, 0.5) &&
           near(moved.notes().notes[0].end(), 1.0));

      Take waiting;
      waiting.set(waiting.clip, "play", 0.0f);
      waiting.record(true);
      waiting.play();
      waiting.tap(60, 1.0, 1.5);
      waiting.to(2.0);
      TEST("A clip that does not play has no place for a note", waiting.count() == 0);
   }

   void testEnds()
   {
      Take loop;
      loop.record(true);
      loop.play();
      loop.tap(60, 3.0, 5.0);
      loop.to(5.5);
      TEST("A note held over the loop point ends there", loop.count() == 1 && near(loop.notes().notes[0].start, 3.0) &&
                                                         near(loop.notes().notes[0].end(), 4.0, 1e-9));

      Take off;
      off.record(true);
      off.play();
      off.to(1.0);
      off.key(60, true);
      off.to(2.0);
      off.record(false);
      off.to(2.25);
      const bool ended = off.count() == 1 && near(off.notes().notes[0].length, 1.0);
      off.to(3.0);
      off.key(60, false);
      off.to(3.25);
      TEST("A note held when Record goes off ends there", ended && off.count() == 1 && off.canvas.undoDepth() == 1);

      Take stop;
      stop.record(true);
      stop.play();
      stop.to(1.0);
      stop.key(60, true);
      stop.key(64, true);
      stop.to(2.5);
      stop.canvas.setTransportPlaying(false);
      float armed = 1.0f;
      stop.canvas.getModuleControlValue(stop.clip, "record", armed);
      TEST("Stop switches Record off", armed == 0.0f);
      stop.run(256);
      TEST("...and ends the notes held", stop.count() == 2 && near(stop.notes().notes[0].length, 1.5) &&
                                         near(stop.notes().notes[1].length, 1.5) && stop.canvas.undoDepth() == 1);
      stop.run(4096);
      TEST("...once", stop.count() == 2);

      // A player that renders no block after Stop (the main-thread ones): the host ends the take.
      Take halted;
      halted.record(true);
      halted.play();
      halted.to(1.0);
      halted.key(60, true);
      halted.to(1.5);
      halted.canvas.setTransportPlaying(false);
      halted.engine.endClipCaptures();
      halted.engine.endClipCaptures();
      halted.pump();
      const bool there = halted.count() == 1 && near(halted.notes().notes[0].length, 0.5);
      halted.run(1024);
      TEST("...also when nothing is rendered any more", there && halted.count() == 1 && halted.canvas.undoDepth() == 1);

      Take part;
      part.record(true);
      part.play();
      part.to(1.0);
      part.key(60, true);
      part.to(1.5);
      part.set(part.clip, "start", 2.0f);
      part.to(1.75);
      TEST("So does another start of the loop", part.count() == 1 && near(part.notes().notes[0].length, 0.5));

      Take again;
      again.record(true);
      again.play();
      again.to(1.0);
      again.key(60, true);
      again.to(1.5);
      again.key(60, true); // no note-off between
      again.to(2.0);
      again.key(60, false);
      again.to(2.25);
      TEST("The same key again ends the note before", again.count() == 2 && near(again.notes().notes[0].length, 0.5) &&
                                                      near(again.notes().notes[1].length, 0.5));

      Take grow({}, 4.0);
      grow.set(grow.clip, "loop", 0.0f);
      grow.record(true);
      grow.play();
      grow.tap(60, 3.0, 3.5);
      grow.tap(62, 6.0, 9.0);
      grow.tap(64, 9.5, 10.0);
      grow.to(10.5);
      TEST("With Loop off the clip grows by whole bars",
           grow.count() == 3 && grow.notes().length == 12.0 && near(grow.notes().notes[1].length, 3.0) &&
           near(grow.notes().notes[2].start, 9.5));
      TEST("...as one undo step with its notes", grow.canvas.undo() && grow.count() == 0 && grow.notes().length == 4.0);
   }

   void testReplace()
   {
      const std::vector<ClipNote> old = { note(0, 0.5, 40), note(1, 0.5, 41), note(2, 0.5, 42), note(3, 0.5, 43) };
      Take take(old);
      take.play();
      take.to(4.75);
      const int before = take.noteOns;
      take.record(true, true);
      take.tap(72, 5.25, 5.75);
      take.to(6.9);
      const int during = take.noteOns - before;
      take.record(false);
      take.to(7.5);
      TEST("Replace takes away the notes it passes, and only those",
           take.count() == 3 && take.notes().notes[0].pitch == 40 && take.notes().notes[1].pitch == 72 && take.notes().notes[2].pitch == 43);
      TEST("...which are not heard", during == 1);
      TEST("...and are back with one undo", take.canvas.undo() && take.notes().notes == old);

      Take round(old);
      round.play();
      round.to(0.75);
      round.record(true, true);
      round.tap(72, 1.0, 1.25);
      round.tap(74, 5.5, 5.75); // the second pass
      round.to(9.0);
      TEST("After one round it adds: what was just played stays",
           round.count() == 2 && round.notes().notes[0].pitch == 72 && round.notes().notes[1].pitch == 74);

      Take over(old);
      over.play();
      over.to(0.75);
      over.record(true, false);
      over.tap(72, 1.25, 1.5);
      over.to(4.0);
      TEST("Overdub keeps everything", over.count() == 5);
   }

   /** The beats of the clip's note-ons, on the MIDI output, over `beats` from the start. */
   std::vector<double> played(Take& take, double beats)
   {
      std::vector<double> at;
      take.play();
      const int from = static_cast<int>(take.left.size());
      while (static_cast<int>(take.left.size()) - from < beats * kBeat)
      {
         const int before = take.noteOns;
         const double beat = static_cast<double>(static_cast<int>(take.left.size()) - from) / kBeat;
         take.run(8, 8);
         for (int i = before; i < take.noteOns; ++i)
            at.push_back(beat);
      }
      return at;
   }

   void testQuantize()
   {
      const std::vector<ClipNote> loose = { note(0.07, 0.5, 60), note(0.93, 0.25, 62), note(2.6, 0.2, 64) };
      const double slack = 9.0 * kFrameBeats;
      const auto beatsAt = [&](float amount, std::vector<double> want)
      {
         Take take(loose);
         take.set(take.clip, "quantize", amount);
         take.set(take.clip, "quantizeGrid", 1.0f); // eighths
         const auto at = played(take, 4.0);
         bool same = at.size() == want.size() && take.notes().notes == loose;
         for (size_t i = 0; same && i < want.size(); ++i)
            same = near(at[i], want[i], slack);
         if (!same)
         {
            printf("  amount %g:", amount);
            for (double beat : at)
               printf(" %.4f", beat);
            printf("\n");
         }
         return same;
      };
      TEST("Quantize moves notes to the grid and leaves the clip alone", beatsAt(1.0f, { 0.0, 1.0, 2.5 }));
      TEST("...halfway at half the amount", beatsAt(0.5f, { 0.035, 0.965, 2.55 }));
      TEST("...and not at all at 0", beatsAt(0.0f, { 0.07, 0.93, 2.6 }));

      // Order and order alone: any amount on any grid, with swing after it, keeps the notes in order.
      std::mt19937 random(12);
      bool ordered = true, inside = true, inverse = true;
      for (int i = 0; i < 4000; ++i)
      {
         ClipRegion region;
         region.length = 0.25 + static_cast<double>(random() % 4000) / 960.0;
         region.quantize = random() % 4 == 0 ? 1.0 : static_cast<double>(random() % 1000) / 1000.0;
         region.quantizeGrid = std::vector<double>{ 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 }[random() % 6];
         region.swing = random() % 2 ? static_cast<double>(random() % 1000) / 1000.0 : 0.0;
         region.grid = random() % 2 ? 0.5 : 0.25;
         double before = -1.0;
         for (int k = 0; k < 40; ++k)
         {
            const double x = region.length * k / 40.0;
            const ClipNotePlace place = placeClipNote(region, x, x + 0.1);
            const double beat = place.from + (place.nextPass ? region.length : 0.0);
            ordered = ordered && beat >= before - 1e-9;
            inside = inside && place.to >= place.from && place.to <= region.length + 1e-9;
            inverse = inverse && std::fabs(unswungBeat(region, swungBeat(region, x)) - x) < 1e-9;
            before = beat;
         }
      }
      TEST("No amount changes the order of two notes", ordered && inside && inverse);

      // The downbeat, played a little early and held: with quantize it belongs to the next pass.
      Take early;
      early.set(early.clip, "quantize", 1.0f);
      early.set(early.clip, "quantizeGrid", 0.0f);
      early.record(true);
      early.play();
      early.tap(60, 3.9, 5.0);
      early.to(5.5);
      TEST("A key just before the loop point keeps its length",
           early.count() == 1 && near(early.notes().notes[0].start, 3.9) && near(early.notes().notes[0].length, 1.1));
      const int heard = early.noteOns;
      early.record(false);
      early.to(7.9);
      const int still = early.noteOns;
      early.to(8.05);
      const bool onBeat = early.noteOns == still + 1 && early.held[60] == 1;
      early.to(8.9);
      const bool holds = early.held[60] == 1;
      early.to(9.2);
      TEST("...and quantized it starts the next pass, for all of it", heard == 1 && still == heard && onBeat && holds && early.held[60] == 0);
      Take first({ note(3.9, 1.1, 60) });
      first.set(first.clip, "quantize", 1.0f);
      first.set(first.clip, "quantizeGrid", 0.0f);
      const auto at = played(first, 8.5);
      TEST("...the first one included", at.size() == 3 && near(at[0], 0.0, slack) && near(at[1], 4.0, slack) && near(at[2], 8.0, slack));

      // Swaying the amount while notes sound neither repeats nor loses one.
      Take sway({ note(0.1, 0.6, 60), note(0.9, 0.2, 61), note(1.6, 0.3, 62), note(2.4, 0.5, 63), note(3.8, 0.2, 64) });
      sway.set(sway.clip, "quantizeGrid", 0.0f);
      sway.play();
      for (int b = 0; b < 64 * 187; ++b)
      {
         sway.set(sway.clip, "quantize", static_cast<float>(random() % 100) / 101.0f);
         sway.run(128);
      }
      const int passes = static_cast<int>(sway.left.size()) / (4 * kBeat);
      TEST("A moving amount plays every note once", std::abs(sway.noteOns - 5 * passes) <= 5 && sway.midiFaults == 0);
   }

   /** Recording with quantize: the key is heard once, not again when its note moves to the grid. */
   void testHeardOnce()
   {
      bool once = true;
      std::mt19937 random(77);
      for (int run = 0; run < 24; ++run)
      {
         Take take({}, 8.0);
         take.set(take.clip, "quantize", 1.0f);
         take.set(take.clip, "quantizeGrid", static_cast<float>(run % 6));
         take.set(take.clip, "swing", run % 3 == 0 ? 0.7f : 0.0f);
         take.set(take.clip, "loop", run % 4 == 3 ? 0.0f : 1.0f);
         take.record(true);
         take.play();
         int keys = 0;
         double at = 0.05;
         while (at < 7.0)
         {
            const double length = 0.02 + static_cast<double>(random() % 300) / 1000.0;
            take.tap(40 + keys % 40, at, at + length);
            at += length + static_cast<double>(random() % 200) / 1000.0;
            ++keys;
         }
         take.to(7.95);
         const bool same = take.noteOns == keys && take.midiFaults == 0;
         if (!same)
            printf("  take %d: %d keys, %d heard, %d faults\n", run, keys, take.noteOns, take.midiFaults);
         once = once && same;
      }
      TEST("While recording, every key is heard once, quantized or not", once);
   }

   void testExpression()
   {
      Take take;
      take.record(true);
      take.play();
      take.to(1.0);
      take.key(60, true, 7, { 0.5f, 0.2f, 0.25f });
      take.key(60, true, 8, { -2.0f, 0.1f, 0.0f }); // the same pitch with another finger
      take.to(1.25);
      for (const float pressure : { 0.6f, 0.9f, 0.3f })
      {
         take.express(7, { 1.5f, pressure, 0.9f });
         take.run(256);
      }
      take.to(1.5);
      take.key(60, false, 7);
      take.to(1.75);
      take.key(60, false, 8);
      take.to(2.0);
      const NoteClip clip = take.notes();
      TEST("Two fingers on one pitch are two notes", clip.notes.size() == 2 && clip.expressions.size() == 2);
      const NoteExpression a = clip.expressions.empty() ? NoteExpression{} : clip.expressions[clip.notes[0].length < clip.notes[1].length ? 0 : 1];
      TEST("Bend and slide are kept as the note began, pressure at its highest",
           near(a.pitchBend, 0.5, 1e-3) && near(a.slide, 0.25, 1e-3) && near(a.pressure, 0.9, 1e-3));

      // And back out: the note-on carries them, and the note-off names the same gesture.
      NoteClip bent = clipOf(4.0, { note(0.5, 1.0, 60), note(2.0, 0.5, 64) });
      bent.expressions = { NoteExpression{ -1.0f, 0.75f, 0.5f } };
      bent.notes[0].expression = 0;
      Rig rig;
      const auto ids = rig.chain({ "noteclip", "velocityscaler", "oscillator", "output" });
      rig.canvas.setModuleNoteClip(ids[0], bent);
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      std::vector<AudioGraphEngine::MidiOutNote> out;
      rig.sentNotes = &out;
      rig.run(4 * kBeat);
      const bool four = out.size() == 4;
      TEST("A clip plays the expression its notes have",
           four && out[0].isNoteOn && out[0].noteId >= 0x400000 && near(out[0].expression.pitchBend, -1.0, 1e-3) &&
           near(out[0].expression.pressure, 0.75, 1e-3) && near(out[0].expression.slide, 0.5, 1e-3));
      TEST("...its note-off ends that gesture, and a plain note has none",
           four && !out[1].isNoteOn && out[1].noteId == out[0].noteId && out[2].noteId == 0 && out[3].noteId == 0);

      Rig plain;
      const auto other = plain.chain({ "noteclip", "velocityscaler", "oscillator", "output" });
      bent.notes[0].expression = -1;
      plain.canvas.setModuleNoteClip(other[0], bent);
      plain.canvas.setTransportPlaying(true);
      plain.rewind();
      plain.run(4 * kBeat);
      const int difference = firstDifference(rig.left, plain.left);
      TEST("...and it is heard", difference >= kBeat / 2 && difference < kBeat);
   }

   void testUndoAndEdits()
   {
      Take take;
      take.record(true);
      take.play();
      take.tap(60, 0.5, 0.75);
      take.tap(62, 1.0, 1.25);
      take.to(1.5);
      TEST("A take under way counts as something to undo", take.canvas.undoDepth() == 1 && take.count() == 2);
      NoteClip edited = take.notes();
      edited.notes[0].pitch = 72;
      take.canvas.setModuleNoteClip(take.clip, edited);
      take.tap(64, 2.0, 2.25);
      take.record(false);
      take.to(3.0);
      const bool three = take.count() == 3 && take.canvas.undoDepth() == 3;
      take.canvas.undo();
      const bool first = take.count() == 2 && take.notes().notes[0].pitch == 72;
      take.canvas.undo();
      const bool second = take.count() == 2 && take.notes().notes[0].pitch == 60;
      take.canvas.undo();
      TEST("An edit during a take stands between its two halves", three && first && second && take.count() == 0);

      Take twice;
      twice.record(true);
      twice.play();
      twice.tap(60, 0.5, 0.75);
      twice.to(1.0);
      twice.canvas.undo();
      const bool gone = twice.count() == 0;
      twice.tap(62, 1.5, 1.75);
      twice.to(2.0);
      TEST("Undo takes back what is recorded so far, and recording goes on",
           gone && twice.count() == 1 && twice.canvas.undoDepth() == 1 && twice.canvas.redoDepth() == 0);

      const std::string json = serializePatchState(twice.canvas.createStateSnapshot(), 0);
      TEST("Record is not saved with a patch", json.find("\"record\"") == std::string::npos && json.find("\"recordMode\"") != std::string::npos);
      std::string armed = json;
      armed.replace(armed.find("\"recordMode\""), 12, "\"record\":1,\"recordMode\"");
      ModuleCanvas::StateSnapshot loaded;
      int view = 0;
      std::string error;
      Rig fresh;
      const bool read = deserializePatchState(armed, loaded, view, error) && fresh.canvas.applyStateSnapshot(loaded);
      float record = 1.0f;
      fresh.canvas.getModuleControlValue(fresh.canvas.findFirstModuleOfType("noteclip"), "record", record);
      TEST("...nor switched on by one", read && record == 0.0f);
      twice.canvas.setSelection({ twice.clip });
      const auto copies = twice.canvas.duplicateSelection();
      twice.canvas.getModuleControlValue(copies.empty() ? -1 : copies[0], "record", record);
      TEST("...nor by a copy", copies.size() == 1 && record == 0.0f);

      // A note on its way when another patch is loaded belongs to neither.
      Take old;
      old.record(true);
      old.play();
      old.pumping = false;
      old.tap(60, 0.5, 0.75);
      old.to(1.0);
      ModuleCanvas::StateSnapshot next;
      const bool swapped = deserializePatchState(serializePatchState(old.canvas.createStateSnapshot(), 0), next, view, error) &&
                           old.canvas.applyStateSnapshot(next);
      old.pump();
      const auto notes = old.canvas.moduleNoteClip(old.canvas.findFirstModuleOfType("noteclip"));
      TEST("A note recorded into the patch before is not added to this one",
           swapped && notes && notes->notes.empty() && old.canvas.undoDepth() == 0);

      Take gone2;
      gone2.record(true);
      gone2.play();
      gone2.to(0.5);
      gone2.key(60, true);
      gone2.to(1.0);
      gone2.canvas.deleteModule(gone2.clip);
      gone2.key(60, false);
      gone2.to(2.0);
      TEST("Deleting the module ends the take", gone2.canvas.undo() && gone2.count() == 0);
   }

   void testLimits()
   {
      std::vector<ClipNote> many;
      for (size_t i = 0; i < kMaxClipNotes - 1; ++i)
         many.push_back(note(3.0 + static_cast<double>(i % 960) / 960.0, 0.01, static_cast<int>(i % 40)));
      Take take(many);
      std::vector<std::string> notices;
      take.canvas.setNoticeListener([&](const std::string& text)
                                    {
                                       notices.push_back(text);
                                    });
      take.record(true);
      take.play();
      for (int i = 0; i < 4; ++i)
         take.tap(84 + 12 * (i % 3), 0.25 * i + 0.1, 0.25 * i + 0.2);
      take.to(1.25);
      TEST("A full clip takes no more notes, loses none and says so once",
           take.notes().notes.size() == kMaxClipNotes && take.notes().notes[0].pitch == 84 && notices.size() == 1 &&
           notices[0].find("full") != std::string::npos);

      // Nobody reads the ring: the engine goes on, and the count of what was lost arrives with the rest.
      Take flood;
      std::vector<std::string> lost;
      flood.canvas.setNoticeListener([&](const std::string& text)
                                     {
                                        lost.push_back(text);
                                     });
      flood.pumping = false;
      flood.record(true);
      flood.play();
      for (int i = 0; i < 1500; ++i)
      {
         flood.key(30 + i % 60, true);
         flood.run(64, 64);
         flood.key(30 + i % 60, false);
         flood.run(64, 64);
      }
      flood.pump();
      const int kept = flood.count();
      flood.key(20, true);
      flood.run(128);
      flood.key(20, false);
      flood.run(128);
      flood.pump();
      TEST("A ring nobody reads drops notes and counts them",
           kept == static_cast<int>(ClipCapture::kCapacity) - 1 && lost.size() == 1 && lost[0].find("not recorded") != std::string::npos);
   }

   /** Keys, Record, modes, controls, edits, undo and the transport at random. */
   void testRandomRecording()
   {
      int faults = 0, stuck = 0, loud = 0, recorded = 0, unsound = 0;
      for (unsigned seed = 0; seed < 24; ++seed)
      {
         std::mt19937 random(seed + 1870);
         const auto upTo = [&random](int n)
         {
            return static_cast<int>(random() % static_cast<unsigned>(n));
         };
         Rig rig;
         const char* middles[] = { "velocityscaler", "notedelayer", "arpeggiator", "chorder" };
         const auto ids = rig.chain({ "noteclip", middles[seed % 4], "oscillator", "output" });
         const int clip = ids[0];
         rig.canvas.setModuleNoteClip(clip, clipOf(1.0 + upTo(6) * 0.5, { note(0.2, 0.5, 50), note(0.9, 2.0, 55) }));
         rig.canvas.clearUndoHistory();
         rig.canvas.setTransportPlaying(true);
         rig.rewind();
         bool down[128] = {};
         for (int s = 0; s < 260; ++s)
         {
            const int pitch = 48 + upTo(12);
            switch (upTo(20))
            {
               case 0:
               case 1:
                  rig.set(clip, "record", upTo(4) != 0 ? 1.0f : 0.0f);
                  break;
               case 2:
                  rig.set(clip, "recordMode", static_cast<float>(upTo(2)));
                  break;
               case 3:
                  rig.set(clip, "quantize", static_cast<float>(upTo(5)) * 0.25f);
                  break;
               case 4:
                  rig.set(clip, "quantizeGrid", static_cast<float>(upTo(6)));
                  break;
               case 5:
                  rig.set(clip, "loop", upTo(3) != 0 ? 1.0f : 0.0f);
                  break;
               case 6:
                  rig.set(clip, upTo(2) ? "start" : "length", static_cast<float>(upTo(4)) * 0.5f);
                  break;
               case 7:
                  rig.set(clip, "swing", static_cast<float>(upTo(3)) * 0.5f);
                  break;
               case 8:
                  rig.canvas.undo();
                  break;
               case 9:
                  rig.canvas.redo();
                  break;
               case 10:
                  rig.canvas.setTransportPlaying(upTo(5) != 0);
                  break;
               case 11:
               {
                  NoteClip edited = *rig.canvas.moduleNoteClip(clip);
                  if (!edited.notes.empty())
                     edited.notes.erase(edited.notes.begin() + upTo(static_cast<int>(edited.notes.size())));
                  rig.canvas.setModuleNoteClip(clip, edited);
                  break;
               }
               case 12:
                  rig.set(clip, "transpose", static_cast<float>(upTo(5) - 2));
                  break;
               case 13:
                  rig.set(clip, "play", upTo(4) != 0 ? 1.0f : 0.0f);
                  break;
               default:
                  down[pitch] = !down[pitch];
                  rig.key(pitch, down[pitch], pitch % 3 == 0 ? pitch : 0, { 0.1f, 0.2f, 0.3f });
                  break;
            }
            rig.run(128 * (1 + upTo(30)), 128 << upTo(4));
            const auto now = rig.canvas.moduleNoteClip(clip);
            unsound += noteClipIsNormal(*now) ? 0 : 1;
            recorded = std::max(recorded, static_cast<int>(now->notes.size()));
         }
         // Everything off: whatever still sounds or is held now is stuck.
         rig.canvas.setTransportPlaying(true);
         for (int pitch = 0; pitch < 128; ++pitch)
         {
            if (down[pitch])
               rig.key(pitch, false, pitch % 3 == 0 ? pitch : 0);
         }
         rig.set(clip, "record", 0.0f);
         rig.run(256);
         rig.canvas.setModuleNoteClip(clip, NoteClip{});
         rig.run(4 * kBeat);
         // A delayed note may start under a key that is down, with or without a recording.
         const int twice = seed % 4 == 1 ? 0 : rig.midiFaults - rig.offsOfNothing;
         if (twice || rig.midiHeld() || rig.tail(kBeat) > 1.0e-4f)
            printf("  seed %u (%s): %d faults of which %d offs, %d held, tail %g\n", seed, middles[seed % 4], rig.midiFaults,
                   rig.offsOfNothing, rig.midiHeld(), rig.tail(kBeat));
         faults += twice;
         stuck += rig.midiHeld();
         loud += rig.tail(kBeat) > 1.0e-4f ? 1 : 0;
      }
      printf("  24 patches of 260 random steps: clips of up to %d notes, %d faults, %d held, %d sounding\n", recorded, faults, stuck, loud);
      TEST("Random recording and editing while playing leave no note stuck", stuck == 0 && loud == 0 && recorded > 5);
      TEST("...and start none twice", faults == 0);
      TEST("...and every clip made is a sound one", unsound == 0);
   }

   void testExport()
   {
      // Recorded at one block size, with swing, quantize and expression...
      Take take({ note(0.5, 0.25, 48) });
      take.set(take.clip, "swing", 0.4f);
      take.record(true);
      take.play();
      std::mt19937 random(187);
      double at = 0.03;
      for (int i = 0; at < 7.5; ++i)
      {
         const double length = 0.05 + static_cast<double>(random() % 400) / 1000.0;
         take.tap(50 + static_cast<int>(random() % 24), at, at + length, i % 2 ? i + 1 : 0, { 0.3f, 0.5f, 0.2f });
         at += length + static_cast<double>(random() % 100) / 1000.0;
      }
      take.to(8.0);
      take.set(take.clip, "quantize", 0.6f);
      const NoteClip made = take.notes();
      std::vector<float> stereo;
      std::string error;
      constexpr double kSeconds = 5.0;
      // ...and exported while Record is still on, in Replace.
      take.record(true, true);
      const bool rendered = renderGraphOfflinePcm(take.canvas.liveAudioGraphSnapshot(), kSeconds, kRate, stereo, error);
      std::vector<float> exported;
      for (size_t i = 0; i + 1 < stereo.size(); i += 2)
         exported.push_back(stereo[i]);
      for (const int block : { 128, 512, 1024 })
      {
         Take live;
         live.canvas.setModuleNoteClip(live.clip, made);
         live.set(live.clip, "swing", 0.4f);
         live.set(live.clip, "quantize", 0.6f);
         live.play();
         live.run(static_cast<int>(kSeconds * kRate), block);
         const int differ = firstDifference(exported, live.left);
         printf("  a clip of %zu recorded notes, export against live at %d frames: first difference %d, peak %.3f\n", made.notes.size(),
                block, differ, live.peak(0, live.left.size()));
         TEST("A recorded clip exports as it plays, bit for bit",
              rendered && made.notes.size() > 12 && differ == -1 && live.peak(0, live.left.size()) > 0.05f && exported.size() == live.left.size());
      }
   }

   void testWorkletRecords()
   {
      Take take;
      take.record(true);
      take.canvas.setTransportPlaying(true);
      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(take.canvas.liveAudioGraphSnapshot(), wire);
      bespoke_audio_init(kRate, 128);
      const bool applied = bespoke_audio_apply_snapshot(wire.data(), static_cast<int>(wire.size()), 1) == 0;
      std::vector<float> left(128), right(128);
      const auto send = [](int pitch, bool on)
      {
         const int words[4] = { 1, pitch | (on ? 1 << 12 : 0), 0x3f000000, 0 }; // EVENT_NOTE at 0.5
         bespoke_audio_apply_events(words, 1);
      };
      for (int b = 0; b < 1000; ++b)
      {
         if (b == 100 || b == 300)
            send(60, b == 100);
         bespoke_audio_process(left.data(), right.data(), 128, -1.0);
      }
      int words[4 * kClipRecordWords];
      const int count = bespoke_audio_drain_clip_records(words, 4);
      TEST("The worklet hands out what it recorded", applied && count == 1 && bespoke_audio_drain_clip_records(words, 4) == 0);
      take.canvas.applyClipRecords(reinterpret_cast<const ClipRecord*>(words), count);
      TEST("...and the canvas makes notes of it",
           take.count() == 1 && take.notes().notes[0].pitch == 60 && near(take.notes().notes[0].start, 100.0 * 128 / kBeat) &&
           near(take.notes().notes[0].length, 200.0 * 128 / kBeat));

      // Whatever arrives, the clip stays a sound one.
      std::mt19937 random(5);
      bool sound = true;
      for (int i = 0; i < 3000; ++i)
      {
         ClipRecord records[3];
         for (ClipRecord& record : records)
         {
            int32_t raw[kClipRecordWords];
            for (int32_t& word : raw)
               word = static_cast<int32_t>(random());
            std::memcpy(&record, raw, sizeof(record));
            record.moduleId = random() % 8 ? take.clip : static_cast<int>(random() % 6);
            record.kind = static_cast<int32_t>(random() % 5);
            record.lost = 0;
         }
         take.canvas.applyClipRecords(records, 3);
         sound = sound && noteClipIsNormal(take.notes());
      }
      TEST("Records of any bits make a sound clip", sound);
   }
}

void test_clip_record()
{
   printf("\n=== Recording into note clips (#187) ===\n");
   testWhereNotesLand();
   testEnds();
   testReplace();
   testQuantize();
   testHeardOnce();
   testExpression();
   testUndoAndEdits();
   testLimits();
   testRandomRecording();
   testExport();
   testWorkletRecords();
}
