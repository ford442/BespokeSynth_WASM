// Note clips (#174), the data and the player alone: normal form and text, exact beats, loops, swing,
// launches, and a note-off for every note-on whatever happens to the clip, its controls or the
// transport. test_note_clip_graph.cpp runs them in the engine.
#include "test_common.h"

#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/adapters/NoteClipModuleAdapter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace bespoke::wasm;

namespace
{
   constexpr float kRate = 48000.0f;
   constexpr float kBpm = 120.0f;
   /** Beats in one 128-frame piece. */
   constexpr double kPiece = 128.0 / kRate * kBpm / 60.0;

   struct Heard
   {
      double beat;
      int pitch;
      bool on;
      float velocity;
   };

   ClipNote note(double start, double length, int pitch, float velocity = 0.8f)
   {
      ClipNote n;
      n.start = start;
      n.length = length;
      n.pitch = static_cast<int16_t>(pitch);
      n.velocity = velocity;
      return n;
   }

   std::shared_ptr<const NoteClip> clipOf(double length, std::vector<ClipNote> notes)
   {
      NoteClip clip;
      clip.length = length;
      clip.notes = std::move(notes);
      return makeNoteClip(std::move(clip));
   }

   /** The player, driven piece by piece, with everything it says checked on the way. */
   struct Player
   {
      const NoteClipModuleAdapter adapter;
      NoteClipParams params;
      NoteClipState state;
      std::shared_ptr<const NoteClip> clip;
      double beat = 0.0;
      double piece = kPiece;
      int room = 64;
      std::vector<Heard> heard;
      bool sounding[128] = {};
      int count = 0;
      /** A note-on for a sounding pitch, a note-off for a silent one, or events out of order. */
      int faults = 0;

      explicit Player(std::shared_ptr<const NoteClip> first)
      {
         swap(std::move(first));
      }

      void swap(std::shared_ptr<const NoteClip> next)
      {
         clip = std::move(next);
         params.clip = clip.get();
      }

      void step(double beats, const std::vector<WasmNoteEvent>& input = {})
      {
         WasmNoteEvent out[256];
         int made = 0;
         WasmNoteProcessBlock block;
         block.beatStart = beat;
         block.beatEnd = beat + beats;
         block.bpm = kBpm;
         block.sampleRate = kRate;
         block.numSamples = 128;
         block.notes = input.empty() ? nullptr : input.data();
         block.noteCount = static_cast<int>(input.size());
         adapter.processNotes(&state, &params, block, out, room, made);
         double last = 0.0;
         for (int i = 0; i < made; ++i)
         {
            const WasmNoteEvent& e = out[i];
            // The engine moves an event of an earlier beat to the start of the piece.
            const double at = std::max(e.timeBeats, block.beatStart);
            if (at < last || at >= block.beatEnd || sounding[e.pitch] == e.isNoteOn)
               ++faults;
            last = at;
            count += e.isNoteOn ? 1 : -1;
            sounding[e.pitch] = e.isNoteOn;
            heard.push_back({ at, e.pitch, e.isNoteOn, e.velocity });
         }
         beat = block.beatEnd;
      }

      void run(double until)
      {
         while (beat < until - 1.0e-9)
            step(std::min(piece, until - beat));
      }

      /** The transport stops and starts again at beat 0. */
      void restart()
      {
         adapter.stopRuntimeState(&state);
         beat = 0.0;
      }

      std::vector<Heard> take()
      {
         auto out = std::move(heard);
         heard.clear();
         return out;
      }
   };

   /** "60+0 60-1 ..." with beats to four decimals: what was heard, readable in a failure. */
   std::string shown(const std::vector<Heard>& events)
   {
      std::string text;
      char item[48];
      for (const Heard& e : events)
      {
         std::snprintf(item, sizeof(item), "%s%d%c%.4g", text.empty() ? "" : " ", e.pitch, e.on ? '+' : '-',
                       std::round(e.beat * 10000.0) / 10000.0);
         text += item;
      }
      return text;
   }

   bool heardIs(Player& player, const char* expected)
   {
      const std::string got = shown(player.take());
      if (got == expected)
         return true;
      printf("  expected %s\n  heard    %s\n", expected, got.c_str());
      return false;
   }

   void testNormalForm()
   {
      constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
      constexpr double kInf = std::numeric_limits<double>::infinity();
      NoteClip clip;
      clip.length = kInf;
      clip.notes = { note(2, 1, 64), note(0, 1, 67), note(0, 1, 60), note(kNan, 1, 60), note(1, kInf, 60),
                     note(-1, 1, 60), note(1, 1, 200), note(1, 1, -4), note(3, 0, 62), note(1, 1, 61, 0.0f),
                     note(1, 1, 61, std::nanf("")), note(1, 1, 61, 7.0f), note(1e300, 1, 60) };
      clip.notes[0].expression = 0;
      clip.notes[1].expression = 5; // no such entry
      clip.expressions = { NoteExpression{ 1.0f, 0.5f, 0.25f }, NoteExpression{ 9.0f, 9.0f, 9.0f } };
      const auto made = makeNoteClip(clip);
      bool sorted = true;
      bool sane = true;
      for (size_t i = 0; i < made->notes.size(); ++i)
      {
         const ClipNote& n = made->notes[i];
         sorted = sorted && (i == 0 || made->notes[i - 1].start <= n.start);
         sane = sane && n.pitch >= 0 && n.pitch < 128 && n.velocity > 0.0f && n.velocity <= 1.0f && n.length >= kMinClipNoteBeats &&
                std::isfinite(n.start) && n.end() <= kMaxClipBeats + 1.0;
      }
      printf("  %zu of 13 notes kept, clip of %g beats\n", made->notes.size(), made->length);
      TEST("A clip drops the notes that make no sense", sorted && sane && made->notes.size() >= 5 && made->notes.size() < 10);
      TEST("...has a finite length", std::isfinite(made->length) && made->length >= kMinClipBeats && made->length <= kMaxClipBeats);
      TEST("...keeps only the expression a note uses", made->expressions.size() == 1 && std::fabs(made->expressions[0].pressure - 0.5f) < 1e-4f);
      TEST("...is in the form a snapshot is checked for", noteClipIsNormal(*made));
      TEST("...and has a revision of its own", made->revision != 0 && makeNoteClip(clip)->revision != made->revision);

      NoteClip huge;
      huge.length = kMaxClipBeats;
      for (int i = 0; i < 40000; ++i)
         huge.notes.push_back(note(i * 0.25, 0.25, i % 128));
      TEST("A clip holds at most its limit", makeNoteClip(huge)->notes.size() == kMaxClipNotes);

      NoteClip forged = *made;
      std::swap(forged.notes.front(), forged.notes.back());
      TEST("Notes out of order are not a sound clip", !noteClipIsNormal(forged));
      forged = *made;
      forged.maxNoteLength = 0.0;
      TEST("...nor is a longest note that is not", !noteClipIsNormal(forged));
      forged = *made;
      forged.notes[0].expression = 30000;
      TEST("...nor an expression that is not there", !noteClipIsNormal(forged));
   }

   void testText()
   {
      std::mt19937 random(174);
      NoteClip clip;
      clip.length = 1.0 / 3.0 + 20.0;
      for (int i = 0; i < 300; ++i)
      {
         ClipNote n = note(static_cast<double>(random() % 6000) / 300.0, static_cast<double>(random() % 900 + 1) / 960.0,
                           static_cast<int>(random() % 128), static_cast<float>(random() % 127 + 1) / 127.0f);
         if (i % 7 == 0)
         {
            n.expression = static_cast<int16_t>(clip.expressions.size());
            clip.expressions.push_back({ static_cast<float>(i) / 77.0f, 1.0f / 3.0f, 0.7f });
         }
         clip.notes.push_back(n);
      }
      const auto made = makeNoteClip(clip);
      const std::string text = noteClipToText(*made);
      NoteClip read;
      TEST("A clip's text reads back exactly", noteClipFromText(text, read) && makeNoteClip(read)->sameNotes(*made));
      printf("  300 notes: %zu bytes of text\n", text.size());
      TEST("...and is the same text again", noteClipToText(*makeNoteClip(read)) == text);
      TEST("An empty clip has a text too", noteClipFromText(noteClipToText(NoteClip{}), read) && read.notes.empty() && read.length == kDefaultClipBeats);

      const char* junk[] = { "", "{", "[]", "null", "7", "{}", R"({"length":4})", R"({"notes":3})", "\"clip\"" };
      bool refused = true;
      for (const char* bad : junk)
      {
         NoteClip kept;
         kept.length = 7.0;
         if (noteClipFromText(bad, kept) || kept.length != 7.0)
         {
            printf("  accepted: %s\n", bad);
            refused = false;
         }
      }
      TEST("Text that is no clip is refused and changes nothing", refused);
      TEST("A senseless note inside one is dropped",
           noteClipFromText(R"({"length":4,"notes":[[0,1,60,0.5],[1],["a",1,60,1],{},[1,1,1e99,1],[2,1,62,0.5,1]]})", read) &&
           read.notes.size() >= 2 && read.notes.front().pitch == 60);
   }

   void testBeats()
   {
      const double third = 1.0 / 3.0;
      Player player(clipOf(4.0, { note(0, 0.5, 60), note(third, 0.25, 62), note(2.0 * third, third, 64), note(3.5, 1.0, 65) }));
      player.run(9.1);
      TEST("Notes play on their own beats, and one that crosses the loop's end stops there",
           heardIs(player,
                   "60+0 62+0.3333 60-0.5 62-0.5833 64+0.6667 64-1 65+3.5 65-4 "
                   "60+4 62+4.333 60-4.5 62-4.583 64+4.667 64-5 65+7.5 65-8 "
                   "60+8 62+8.333 60-8.5 62-8.583 64+8.667 64-9"));
      TEST("...each note-on once, each with its note-off", player.faults == 0);

      Player velocity(clipOf(4.0, { note(0, 1, 60, 0.31f) }));
      velocity.run(0.5);
      TEST("Velocity is the note's", velocity.heard.size() == 1 && velocity.heard[0].velocity == 0.31f);

      // The same clip whatever the pieces are.
      std::mt19937 random(7);
      NoteClip busy;
      busy.length = 8.0;
      for (int i = 0; i < 200; ++i)
         busy.notes.push_back(note(static_cast<double>(random() % 7680) / 960.0, static_cast<double>(random() % 1000 + 1) / 960.0,
                                   30 + static_cast<int>(random() % 60)));
      const auto shared = makeNoteClip(busy);
      Player even(shared);
      even.run(40.0);
      Player uneven(shared);
      while (uneven.beat < 40.0 - 1e-9)
         uneven.step(std::min(40.0 - uneven.beat, static_cast<double>(random() % 128 + 1) / 128.0 * kPiece));
      TEST("How the transport is cut into pieces does not matter",
           shown(even.heard) == shown(uneven.heard) && even.heard.size() > 1500 && even.faults + uneven.faults == 0);
   }

   void testRegion()
   {
      const auto clip = clipOf(8.0, { note(0, 1, 60), note(2, 1, 62), note(3, 3, 63), note(5, 1, 65) });
      Player player(clip);
      player.params.start = 2.0f;
      player.params.length = 2.0f;
      player.run(4.5);
      TEST("A region loops on its own and cuts what crosses its end",
           heardIs(player, "62+0 62-1 63+1 63-2 62+2 62-3 63+3 63-4 62+4"));
      TEST("...cleanly", player.faults == 0);

      Player once(clip);
      once.params.loop = false;
      once.run(20.0);
      TEST("Without Loop it plays once", heardIs(once, "60+0 60-1 62+2 62-3 63+3 65+5 63-6 65-6"));

      Player beyond(clip);
      beyond.params.start = 5.0f;
      beyond.params.length = 4.0f;
      beyond.run(5.0);
      TEST("A region past the clip's end is silent there", heardIs(beyond, "65+0 65-1 65+4"));

      Player empty(clipOf(4.0, {}));
      empty.run(12.0);
      Player nowhere(clip);
      nowhere.params.start = 100.0f;
      nowhere.run(12.0);
      TEST("An empty clip and a region with nothing in it play nothing", empty.heard.empty() && nowhere.heard.empty());

      // The region changes under a sounding note.
      Player moved(clip);
      moved.run(3.5);
      moved.take();
      moved.params.length = 4.0f; // ends note 63 (3..6) at beat 4
      moved.run(4.5);
      TEST("A shorter region ends a note early", heardIs(moved, "63-4 60+4"));
      moved.run(7.5);
      moved.take();
      moved.params.start = 2.0f; // the pass from beat 4 is at 5.5 now, still under note 63
      moved.run(8.2);
      TEST("A moved region keeps the notes it still plays", heardIs(moved, "63-8 62+8") && moved.faults == 0);
   }

   void testChords()
   {
      // 100 notes at once through a buffer of 16: late, never lost, never stuck.
      std::vector<ClipNote> wall;
      for (int pitch = 10; pitch < 110; ++pitch)
         wall.push_back(note(0, 1, pitch));
      Player player(clipOf(4.0, wall));
      player.room = 16;
      player.run(0.5);
      TEST("A chord larger than one piece can hold starts over the next ones", player.count == 100 && player.faults == 0);
      player.run(3.0);
      TEST("...and ends", player.count == 0 && player.faults == 0);
      player.run(4.5);
      TEST("...and is there in the next pass", player.count == 100 && player.faults == 0);

      Player doubled(clipOf(4.0, { note(0, 1, 60), note(0, 2, 60), note(0, 0.5, 60), note(2.5, 1, 60), note(3, 0.5, 60) }));
      doubled.run(4.0 - 1e-6);
      TEST("The same note twice is one, as long as the longer; a later one retriggers",
           heardIs(doubled, "60+0 60-2 60+2.5 60-3 60+3 60-3.5") && doubled.faults == 0);

      Player back(clipOf(1.0, { note(0, 1, 60) }));
      back.run(3.5);
      TEST("A note as long as the loop is struck again each time", heardIs(back, "60+0 60-1 60+1 60-2 60+2 60-3 60+3") && back.faults == 0);
   }

   void testSwing()
   {
      std::vector<ClipNote> eighths;
      for (int i = 0; i < 8; ++i)
         eighths.push_back(note(i * 0.5, 0.25, 60 + i));
      const auto clip = clipOf(4.0, eighths);
      Player player(clip);
      player.params.swing = 1.0f;
      player.run(1.99);
      TEST("Swing delays every second step and stretches what is inside",
           heardIs(player, "60+0 60-0.375 61+0.75 61-0.875 62+1 62-1.375 63+1.75 63-1.875"));
      Player fine(clip);
      fine.params.swing = 1.0f;
      fine.params.swingGrid = 1;
      fine.run(0.99);
      TEST("...on the grid that is chosen", heardIs(fine, "60+0 60-0.375 61+0.5 61-0.875"));

      Player uneven(clipOf(3.5, eighths));
      uneven.params.swing = 1.0f;
      uneven.run(3.5);
      const auto heard = uneven.take();
      TEST("A half pair at the region's end stays straight",
           heard.size() == 14 && std::fabs(heard[12].beat - 3.0) < 1e-9 && std::fabs(heard[13].beat - 3.25) < 1e-9);

      // A control cable moves swing in every piece.
      Player swayed(clip);
      for (int i = 0; swayed.beat < 40.0; ++i)
      {
         swayed.params.swing = 0.5f + 0.5f * std::sin(static_cast<float>(i) * 0.13f);
         swayed.step(kPiece);
      }
      int ons = 0;
      for (const Heard& e : swayed.heard)
         ons += e.on && e.beat < 40.0 - 1e-6 ? 1 : 0;
      printf("  %d notes in ten bars with swing in motion, %d faults\n", ons, swayed.faults);
      TEST("Swing in motion neither drops nor repeats a note", ons == 80 && swayed.faults == 0);
   }

   void testTranspose()
   {
      Player player(clipOf(4.0, { note(0, 2, 60), note(1, 1, 64), note(3, 0.5, 125) }));
      player.run(0.5);
      player.params.transpose = 7;
      player.run(4.0 - 1e-6);
      TEST("Transpose takes the next notes; one that sounds ends as it began, and none leaves the keyboard",
           heardIs(player, "60+0 71+1 60-2 71-2") && player.faults == 0);
   }

   void testLaunch()
   {
      const auto clip = clipOf(4.0, { note(0, 1, 60), note(1.5, 3, 62) });
      Player player(clip);
      player.run(1.75);
      player.params.play = false;
      player.run(6.0);
      TEST("Play off ends the clip on the bar line, with its notes", heardIs(player, "60+0 60-1 62+1.5 62-4"));
      player.params.play = true;
      player.run(9.1);
      TEST("Play on starts it from the top on the next one", heardIs(player, "60+8 60-9"));
      player.params.play = false;
      player.run(10.0);
      player.params.play = true; // before the bar line it was to stop on
      player.run(12.5);
      TEST("...and back on in time, it never stopped", heardIs(player, "62+9.5 62-12 60+12") && player.faults == 0);

      Player waiting(clip);
      waiting.params.play = false;
      waiting.run(1.0);
      waiting.params.play = true;
      waiting.run(2.0);
      waiting.params.play = false; // before it began
      waiting.run(9.0);
      TEST("A launch that is taken back never plays", waiting.heard.empty());

      Player now(clip);
      now.params.launch = 0;
      now.params.play = false;
      now.run(1.0);
      now.params.play = true;
      now.run(1.0 + 1.6);
      now.params.play = false;
      now.run(5.0);
      std::vector<Heard> heard = now.take();
      TEST("Launch Now starts and stops at once",
           heard.size() == 4 && std::fabs(heard[0].beat - 1.0) < 1e-6 && std::fabs(heard[3].beat - 2.6) < 2.0 * kPiece && now.faults == 0);

      Player far(clip);
      far.params.launch = 4;
      far.params.play = false;
      far.run(1.0);
      far.params.play = true;
      far.run(16.5);
      TEST("Launch on 4 bars waits for them", heardIs(far, "60+16"));

      Player again(clip);
      again.params.loop = false;
      again.run(6.0);
      again.take();
      again.params.play = false;
      again.run(6.5);
      again.params.play = true;
      again.run(9.5);
      TEST("A clip that ran out plays again when Play is switched on", heardIs(again, "60+8 60-9"));
   }

   void testTransport()
   {
      const auto clip = clipOf(4.0, { note(0, 1, 60), note(1.5, 2, 62) });
      Player player(clip);
      player.run(2.0);
      player.take();
      player.beat = 9.75; // a seek
      player.run(12.5);
      TEST("A seek ends what sounds and goes on from there", heardIs(player, "62-9.75 60+12"));
      player.beat = 1.0;
      player.run(1.75);
      TEST("...backwards too", heardIs(player, "60-1 62+1.5"));
      player.take();
      player.restart();
      TEST("A stop leaves its note to be ended", player.count == 1);
      player.run(0.5);
      TEST("...which the next start does before anything plays", heardIs(player, "62-0 60+0") && player.faults == 0);

      Player off(clip);
      off.run(1.75);
      off.take();
      off.restart();
      off.params.play = false;
      off.run(4.0);
      TEST("...even with Play off by then", heardIs(off, "62-0") && off.count == 0);

      // Launched on bar 2, then the transport starts over.
      Player launched(clip);
      launched.params.play = false;
      launched.run(5.0);
      launched.params.play = true;
      launched.run(8.5);
      launched.restart();
      launched.take();
      launched.run(1.25);
      TEST("After a start every clip begins at beat 0", heardIs(launched, "60-0 60+0 60-1"));
   }

   void testEdits()
   {
      const std::vector<ClipNote> notes = { note(0, 1, 60), note(1, 2, 62), note(1, 2, 65), note(3.5, 0.25, 67) };
      const auto edit = [&](size_t index, ClipNote with)
      {
         auto changed = notes;
         changed[index] = with;
         return clipOf(4.0, changed);
      };
      const auto playing = [&]()
      {
         Player player(clipOf(4.0, notes));
         player.run(2.0);
         player.take();
         return player;
      };
      Player same = playing();
      same.swap(edit(3, note(3.25, 0.25, 72)));
      same.run(4.0 - 1e-6);
      TEST("An edit elsewhere leaves the sounding notes alone", heardIs(same, "62-3 65-3 72+3.25 72-3.5"));
      Player longer = playing();
      longer.swap(edit(1, note(1, 2.75, 62)));
      longer.run(4.0 - 1e-6);
      TEST("A sounding note takes its new length", heardIs(longer, "65-3 67+3.5 62-3.75 67-3.75"));
      Player shorter = playing();
      shorter.swap(edit(1, note(1, 0.5, 62)));
      shorter.run(2.5);
      TEST("...ends at once when that has passed", heardIs(shorter, "62-2"));
      Player gone = playing();
      gone.swap(clipOf(4.0, { notes[0], notes[2], notes[3] }));
      gone.run(2.5);
      TEST("A deleted note ends at once", heardIs(gone, "62-2"));
      Player pitched = playing();
      pitched.swap(edit(1, note(1, 2, 74)));
      pitched.run(2.5);
      TEST("...so does one moved to another pitch; it starts there with the next pass", heardIs(pitched, "62-2"));
      Player nudged = playing();
      nudged.swap(edit(1, note(1.25, 2, 62)));
      nudged.run(3.3);
      TEST("One moved a little goes on to its new end", heardIs(nudged, "65-3 62-3.25"));
      Player ahead = playing();
      ahead.swap(edit(1, note(2.5, 1, 62)));
      ahead.run(3.6);
      TEST("One moved ahead of the playhead ends, and plays again there", heardIs(ahead, "62-2 62+2.5 65-3 62-3.5 67+3.5"));
      Player emptied = playing();
      emptied.swap(clipOf(4.0, {}));
      emptied.run(9.0);
      TEST("An emptied clip falls silent", heardIs(emptied, "62-2 65-2"));
      Player bare = playing();
      bare.swap(nullptr);
      bare.run(9.0);
      TEST("...and so does a player without one", heardIs(bare, "62-2 65-2"));
      Player shrunk = playing();
      shrunk.swap(clipOf(2.5, notes));
      shrunk.run(3.0);
      TEST("A shorter clip loops sooner from the launch beat", heardIs(shrunk, "62-2.5 65-2.5 60+2.5"));
      const int faults = same.faults + longer.faults + shorter.faults + gone.faults + pitched.faults + nudged.faults +
                         ahead.faults + emptied.faults + bare.faults + shrunk.faults;
      TEST("No edit leaves a note stuck or strikes one twice", faults == 0);

      // An edit in every piece, of a note that is not sounding.
      Player busy(clipOf(4.0, notes));
      Player calm(clipOf(4.0, notes));
      for (int i = 0; busy.beat < 32.0; ++i)
      {
         busy.swap(clipOf(4.0, notes));
         busy.step(kPiece);
      }
      calm.run(busy.beat);
      TEST("Replacing the clip in every piece changes nothing that is heard", shown(busy.heard) == shown(calm.heard));
   }

   void testInput()
   {
      Player player(clipOf(4.0, { note(0, 2, 60), note(1, 0.5, 64), note(2.5, 0.5, 60) }));
      player.run(0.5);
      const double at = player.beat + 0.25 * kPiece;
      player.step(kPiece, { noteAtBeat(60, 1.0f, true, at), noteAtBeat(72, 1.0f, true, at) });
      player.run(3.5);
      player.step(kPiece, { noteAtBeat(60, 0.0f, false, player.beat), noteAtBeat(72, 0.0f, false, player.beat) });
      player.run(4.5);
      const std::string got = shown(player.take());
      TEST("Keys pass through, and a held key keeps its pitch from the clip",
           got == "60+0 60-0.5013 60+0.5013 72+0.5013 64+1 64-1.5 60-3.5 72-3.5 60+4" ||
           (printf("  heard %s\n", got.c_str()), false));
      TEST("...without a double strike", player.faults == 0);
   }

   /** Straight from the definition, for the property test: every note-on of `clip` in [from, to). */
   std::vector<Heard> expectedOns(const NoteClipParams& params, const NoteClip& clip, double launch, double from, double to)
   {
      const auto region = NoteClipModuleAdapter::regionOf(params, &clip);
      std::map<std::pair<long long, int>, Heard> ons;
      for (long long pass = 0; region.length > 0.0 && launch + pass * region.length < to; ++pass)
      {
         if (!region.loop && pass > 0)
            break;
         for (const ClipNote& n : clip.notes)
         {
            const double x = n.start - region.start;
            const int pitch = n.pitch + params.transpose;
            if (x < -1e-7 || x >= region.length - 1e-7 || n.start >= clip.length - 1e-7 || pitch < 0 || pitch > 127)
               continue;
            const double pair = 2.0 * region.grid;
            const double base = std::floor(x / pair) * pair;
            double into = x - base;
            if (base + pair <= region.length + 1e-7)
               into = into < region.grid ? into * (1.0 + 0.5 * region.swing)
                                         : region.grid * (1.0 + 0.5 * region.swing) + (into - region.grid) * (1.0 - 0.5 * region.swing);
            const double beat = launch + static_cast<double>(pass) * region.length + base + into;
            if (beat >= from && beat < to)
               ons[{ std::llround(beat * 1e6), pitch }] = { beat, pitch, true, 0.0f };
         }
      }
      std::vector<Heard> out;
      for (const auto& entry : ons)
         out.push_back(entry.second);
      return out;
   }

   std::string onsOf(const std::vector<Heard>& events, double from)
   {
      std::vector<Heard> ons;
      for (const Heard& e : events)
      {
         if (e.on && e.beat >= from)
            ons.push_back(e);
      }
      std::stable_sort(ons.begin(), ons.end(), [](const Heard& a, const Heard& b)
                       {
                          return std::fabs(a.beat - b.beat) > 1e-6 ? a.beat < b.beat : a.pitch < b.pitch;
                       });
      return shown(ons);
   }

   /** Random edits, controls, keys, seeks and restarts while it plays. */
   void testRandomEdits()
   {
      constexpr int kRuns = 300;
      constexpr int kSteps = 400;
      int faults = 0;
      int stuck = 0;
      int wrong = 0;
      size_t events = 0;
      for (int seed = 0; seed < kRuns; ++seed)
      {
         std::mt19937 random(static_cast<unsigned>(seed));
         const auto upTo = [&random](int n)
         {
            return static_cast<int>(random() % static_cast<unsigned>(n));
         };
         const auto randomNote = [&]()
         {
            return note(upTo(960 * 9) / 960.0, (upTo(960 * 4) + 1) / 960.0, 40 + upTo(20), (upTo(127) + 1) / 127.0f);
         };
         NoteClip clip;
         clip.length = 8.0;
         for (int i = 0; i < 24; ++i)
            clip.notes.push_back(randomNote());
         Player player(makeNoteClip(clip));
         player.room = upTo(4) == 0 ? 6 : 64;
         bool keys[128] = {};
         const auto letGo = [&]()
         {
            for (int pitch = 0; pitch < 128; ++pitch)
            {
               if (keys[pitch])
                  player.step(kPiece, { noteAtBeat(pitch, 0.0f, false, player.beat) });
               keys[pitch] = false;
            }
         };
         for (int s = 0; s < kSteps; ++s)
         {
            std::vector<WasmNoteEvent> input;
            switch (upTo(24))
            {
               case 0:
                  clip.notes.push_back(randomNote());
                  player.swap(makeNoteClip(clip));
                  break;
               case 1:
                  if (!clip.notes.empty())
                     clip.notes.erase(clip.notes.begin() + upTo(static_cast<int>(clip.notes.size())));
                  player.swap(makeNoteClip(clip));
                  break;
               case 2:
                  if (!clip.notes.empty())
                     clip.notes[static_cast<size_t>(upTo(static_cast<int>(clip.notes.size())))] = randomNote();
                  player.swap(makeNoteClip(clip));
                  break;
               case 3:
                  clip.length = (upTo(16) + 1) * 0.5;
                  player.swap(makeNoteClip(clip));
                  break;
               case 4:
                  player.params.start = static_cast<float>(upTo(8)) * 0.5f;
                  break;
               case 5:
                  player.params.length = static_cast<float>(upTo(12)) * 0.75f;
                  break;
               case 6:
                  player.params.swing = static_cast<float>(upTo(5)) * 0.25f;
                  break;
               case 7:
                  player.params.swingGrid = upTo(2);
                  break;
               case 8:
                  player.params.transpose = upTo(25) - 12;
                  break;
               case 9:
                  player.params.play = !player.params.play;
                  break;
               case 10:
                  player.params.loop = !player.params.loop;
                  break;
               case 11:
                  player.params.launch = upTo(5);
                  break;
               case 12:
                  player.beat = upTo(400) * 0.1;
                  break;
               case 13:
                  if (upTo(4) == 0)
                  {
                     letGo();
                     player.restart();
                  }
                  break;
               case 14:
               case 15:
               {
                  const int pitch = 40 + upTo(20);
                  keys[pitch] = !keys[pitch];
                  input.push_back(noteAtBeat(pitch, keys[pitch] ? 0.9f : 0.0f, keys[pitch], player.beat + 0.5 * kPiece));
                  break;
               }
               default:
                  break;
            }
            player.step(kPiece * (upTo(8) + 1), input);
         }
         // Let the keys go and everything settle, then it must play exactly what the clip says.
         player.room = 64;
         letGo();
         player.params.play = false;
         player.run(player.beat + 17.0); // past any stop it waits for
         player.params.play = true;
         player.params.launch = 2;
         player.take();
         const double launch = std::ceil((player.beat - 1e-7) / 4.0) * 4.0;
         player.run(launch + 17.0);
         const auto heard = player.take();
         const std::string expected = shown(expectedOns(player.params, *player.clip, launch, launch, player.beat));
         if (onsOf(heard, launch - 1e-6) != expected)
         {
            if (wrong++ == 0)
               printf("  seed %d\n  expected %s\n  heard    %s\n", seed, expected.c_str(), onsOf(heard, launch - 1e-6).c_str());
         }
         player.params.play = false;
         player.run(player.beat + 5.0);
         faults += player.faults;
         stuck += player.count;
         events += heard.size();
      }
      printf("  %d runs of %d random steps: %d faults, %d stuck, %d wrong, %zu events checked\n", kRuns, kSteps, faults, stuck, wrong, events);
      TEST("Random edits, seeks and stops while playing: no note is struck twice or ended twice", faults == 0);
      TEST("...none is left sounding", stuck == 0);
      TEST("...and the clip plays on as written", wrong == 0 && events > 1000);
   }
}

void test_note_clip()
{
   printf("\n=== Note clips: data and player (#174) ===\n");
   testNormalForm();
   testText();
   testBeats();
   testRegion();
   testChords();
   testSwing();
   testTranspose();
   testLaunch();
   testTransport();
   testEdits();
   testInput();
   testRandomEdits();
}
