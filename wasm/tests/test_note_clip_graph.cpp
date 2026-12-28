// Note clips (#174) in the engine: an edit rebuilds nothing and cuts nothing, a deleted, bypassed or
// unplugged player leaves no note behind (synths, processors after it, MIDI out), exports are what was
// heard, the worklet follows edits, undo and patches keep the notes, and 5000 notes stay cheap.
#include "test_common.h"

#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioProcessPlan.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/OfflineRender.h"
#include "BespokeWasm/WasmPatchState.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace bespoke::wasm;

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
int bespoke_audio_apply_snapshot(const unsigned char* bytes, int length, int reset);
int bespoke_audio_apply_note_clip(const unsigned char* bytes, int length);
void bespoke_audio_process(float* left, float* right, int numFrames, double blockFrame);
const char* bespoke_audio_last_error(void);
}

namespace
{
   constexpr int kRate = 48000;
   constexpr int kMaxBlock = 1024;
   constexpr int kBeat = kRate / 2; // frames at 120 BPM

   ClipNote note(double start, double length, int pitch, float velocity = 0.8f)
   {
      ClipNote n;
      n.start = start;
      n.length = length;
      n.pitch = static_cast<int16_t>(pitch);
      n.velocity = velocity;
      return n;
   }

   NoteClip clipOf(double length, std::vector<ClipNote> notes)
   {
      NoteClip clip;
      clip.length = length;
      clip.notes = std::move(notes);
      return clip;
   }

   /**
    * Recordings of rigs that are gone, for the next ones: a sanitizer build keeps freed memory for a
    * while, and the megabytes of a hundred rigs would not fit.
    */
   std::vector<std::vector<float>>& spareRecordings()
   {
      static std::vector<std::vector<float>> spare;
      return spare;
   }

   /** A canvas and a live engine, wired as the runtime wires them, with what the MIDI output is told. */
   struct Rig
   {
      ModuleCanvas canvas;
      AudioGraphEngine engine;
      std::vector<float> left;
      int held[128] = {};
      int midiFaults = 0; // a note-on for a held pitch, a note-off for a free one
      int offsOfNothing = 0;
      int noteOns = 0;

      ~Rig()
      {
         left.clear();
         spareRecordings().push_back(std::move(left));
      }

      Rig()
      {
         if (!spareRecordings().empty())
         {
            left = std::move(spareRecordings().back());
            spareRecordings().pop_back();
         }
         left.reserve(size_t{ 1 } << 20);
         engine.prepareForBlock(kMaxBlock, 32, 8);
         engine.resetClock();
         engine.setMidiOutCapture(true);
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

      void rewind()
      {
         engine.resetClock();
         engine.prepareRuntimeStates(*canvas.getAudioGraphSnapshot());
      }

      int add(const char* type) { return canvas.createModule(type, 0.0f, 0.0f); }
      void set(int id, const char* control, float value) { canvas.setModuleControlValue(id, control, value); }

      /** A chain of modules, each cabled to the next by its first ports; returns their ids. */
      std::vector<int> chain(const std::vector<const char*>& types)
      {
         std::vector<int> ids;
         for (const char* type : types)
         {
            ids.push_back(add(type));
            if (ids.size() > 1)
               canvas.connectModules(ids[ids.size() - 2], 0, ids.back(), 0);
         }
         return ids;
      }

      void run(int frames, int block = 128)
      {
         static float l[kMaxBlock], r[kMaxBlock];
         float* outputs[2] = { l, r };
         while (frames > 0)
         {
            const int n = std::min(frames, block);
            const auto graph = canvas.getAudioGraphSnapshot();
            gAudioCallbackActive.store(true, std::memory_order_release);
            engine.processBlock(*graph, outputs, 2, n, static_cast<float>(kRate));
            gAudioCallbackActive.store(false, std::memory_order_release);
            left.insert(left.end(), l, l + n);
            frames -= n;
            AudioGraphEngine::MidiOutNote out[512];
            const int count = engine.drainMidiOut(out, 512);
            for (int i = 0; i < count; ++i)
            {
               if (out[i].isExpression)
                  continue;
               int& down = held[out[i].pitch];
               noteOns += out[i].isNoteOn ? 1 : 0;
               midiFaults += (down != 0) == out[i].isNoteOn ? 1 : 0;
               // Offs of nothing are harmless: a stop ends what is out there, and the players end
               // their own notes once more when they start again.
               offsOfNothing += down == 0 && !out[i].isNoteOn ? 1 : 0;
               down = out[i].isNoteOn ? 1 : 0;
            }
         }
      }

      int midiHeld() const
      {
         int sum = 0;
         for (int down : held)
            sum += down;
         return sum;
      }

      float peak(size_t from, size_t to) const
      {
         float worst = 0.0f;
         for (size_t i = from; i < to && i < left.size(); ++i)
            worst = std::max(worst, std::fabs(left[i]));
         return worst;
      }
      /** Loudest of the last `frames`. */
      float tail(int frames) const { return peak(left.size() - static_cast<size_t>(frames), left.size()); }
   };

   int firstDifference(const std::vector<float>& a, const std::vector<float>& b)
   {
      for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
      {
         if (a[i] != b[i])
            return static_cast<int>(i);
      }
      return -1;
   }

   void testEditIsLight()
   {
      const auto build = [](Rig& rig)
      {
         const auto ids = rig.chain({ "noteclip", "oscillator", "filter", "output" });
         rig.canvas.setModuleNoteClip(ids[0], clipOf(4.0, { note(0, 1, 48), note(1, 2.5, 60), note(3.75, 0.25, 72) }));
         rig.canvas.setTransportPlaying(true);
         rig.rewind();
         return ids;
      };
      Rig plain;
      build(plain);
      Rig edited;
      const auto ids = build(edited);
      plain.run(2 * kBeat);
      edited.run(2 * kBeat);
      const uint64_t compiles = audioPlanCompileCount();
      const auto before = edited.canvas.stats();
      const uint64_t prepares = edited.engine.stats().prepareCount;
      // An edit in every block while note 60 sounds, and a knob on its way at the same time.
      const auto turn = [](Rig& rig, int filter, int b)
      {
         rig.set(filter, "cutoff", 400.0f + 40.0f * static_cast<float>(b));
      };
      for (int b = 0; b < 40; ++b)
      {
         edited.canvas.setModuleNoteClip(ids[0], clipOf(4.0, { note(0, 1, 48), note(1, 2.5, 60), note(3.75, 0.25, 40 + b) }));
         turn(plain, ids[2], b);
         turn(edited, ids[2], b);
         plain.run(128);
         edited.run(128);
      }
      const auto after = edited.canvas.stats();
      TEST("An edit compiles no plan and publishes no topology",
           audioPlanCompileCount() == compiles && after.publishCount == before.publishCount &&
           edited.engine.stats().prepareCount == prepares);
      TEST("...but does reach the engine, as a generation of its own",
           after.clipPublishCount == before.clipPublishCount + 40 && after.generation == before.generation + 40);
      const int stop = static_cast<int>(3.75 * kBeat);
      plain.run(stop - static_cast<int>(plain.left.size()));
      edited.run(stop - static_cast<int>(edited.left.size()));
      TEST("40 edits under a sounding note and a moving knob change no sample", firstDifference(plain.left, edited.left) == -1 && edited.tail(kBeat) > 0.01f);
      plain.run(kBeat / 8);
      edited.run(kBeat / 8);
      TEST("...and the edited note plays", firstDifference(plain.left, edited.left) >= stop);

      const uint64_t publishes = edited.canvas.stats().clipPublishCount;
      const int depth = edited.canvas.undoDepth();
      TEST("The same notes again are no edit",
           edited.canvas.setModuleNoteClip(ids[0], *edited.canvas.moduleNoteClip(ids[0])) &&
           edited.canvas.stats().clipPublishCount == publishes && edited.canvas.undoDepth() == depth);
      TEST("Only a clip module takes a clip", !edited.canvas.setModuleNoteClip(ids[1], NoteClip{}) && !edited.canvas.moduleNoteClip(ids[1]));
   }

   /** Whatever takes a sounding clip out of the graph, nothing goes on sounding behind it. */
   void testNothingLeftBehind()
   {
      struct Way
      {
         const char* name;
         std::function<void(Rig&, const std::vector<int>&)> act;
      };
      const Way ways[] = {
         { "deleted", [](Rig& rig, const std::vector<int>& ids)
           {
              rig.canvas.deleteModule(ids[0]);
           } },
         { "bypassed", [](Rig& rig, const std::vector<int>& ids)
           {
              rig.canvas.setModuleEnabled(ids[0], false);
           } },
         { "unplugged", [](Rig& rig, const std::vector<int>& ids)
           {
              rig.canvas.disconnectModules(ids[0], ids[1]);
           } },
         { "emptied", [](Rig& rig, const std::vector<int>& ids)
           {
              rig.canvas.setModuleNoteClip(ids[0], NoteClip{});
           } },
         { "undone", [](Rig& rig, const std::vector<int>&)
           {
              while (rig.canvas.undo())
              {
              }
           } },
      };
      const std::vector<std::vector<const char*>> chains = {
         { "noteclip", "oscillator", "output" },
         { "noteclip", "velocityscaler", "oscillator", "output" },
         { "noteclip", "arpeggiator", "oscillator", "output" },
         { "noteclip", "notedelayer", "chorder", "oscillator", "output" },
      };
      bool silent = true;
      bool ended = true;
      bool clean = true;
      for (const auto& types : chains)
      {
         for (const Way& way : ways)
         {
            Rig rig;
            const auto ids = rig.chain(types);
            rig.canvas.setModuleNoteClip(ids[0], clipOf(8.0, { note(0, 7.5, 60), note(0, 7.5, 64) }));
            const int keep = rig.add("oscillator"); // so the undo has something to stop at
            rig.canvas.connectModules(keep, 0, ids.back(), 0);
            rig.set(keep, "volume", 0.0f);
            rig.canvas.setTransportPlaying(true);
            rig.rewind();
            rig.run(2 * kBeat);
            const bool heard = rig.tail(kBeat) > 0.01f && rig.noteOns > 0;
            way.act(rig, ids);
            rig.run(4 * kBeat);
            // An uncabled oscillator drones by design; a deleted or bypassed source still is a cable.
            const bool drones = types.size() == 3 && std::string(way.name) != "emptied" && std::string(way.name) != "bypassed";
            const bool quiet = drones || rig.tail(kBeat) < 1.0e-4f;
            // An unplugged clip plays on for the MIDI output alone, until its notes end.
            if (std::string(way.name) == "unplugged")
               rig.run(kBeat + 3 * kBeat / 4);
            if (!heard || !quiet || rig.midiHeld() != 0 || rig.midiFaults != rig.offsOfNothing)
               printf("  %s before %s: heard %d (%d notes, %zu cables), tail %g, MIDI out holds %d, %d faults\n", way.name, types[1], heard,
                      rig.noteOns, rig.canvas.getConnections().size(), rig.tail(kBeat), rig.midiHeld(), rig.midiFaults);
            silent = silent && heard && quiet;
            ended = ended && rig.midiHeld() == 0;
            clean = clean && rig.midiFaults == (std::string(way.name) == "unplugged" ? rig.offsOfNothing : 0);
         }
      }
      TEST("A clip that is deleted, bypassed, unplugged, emptied or undone leaves nothing sounding", silent);
      TEST("...and nothing held on the MIDI output", ended);
      TEST("...which gets each note-off once", clean);

      // The module after the player goes instead.
      Rig rig;
      const auto ids = rig.chain({ "noteclip", "velocityscaler", "oscillator", "output" });
      rig.canvas.setModuleNoteClip(ids[0], clipOf(8.0, { note(0, 7.5, 60) }));
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      rig.run(kBeat);
      rig.canvas.deleteModule(ids[1]);
      rig.run(kBeat);
      TEST("Deleting the processor after it ends its notes too", rig.midiHeld() <= 1 && rig.midiFaults == 0);
      rig.canvas.setTransportPlaying(false);
      rig.run(1024);
      TEST("A stop ends everything on the MIDI output", rig.midiHeld() == 0 && rig.midiFaults == 0);
   }

   /** A note that sounds at a stop, by what is behind the clip: is it still there after the next start? */
   bool soundsAfterRestart(const char* behind)
   {
      Rig rig;
      const auto ids = rig.chain({ "noteclip", behind, "oscillator", "output" });
      rig.canvas.setModuleNoteClip(ids[0], clipOf(8.0, { note(0, 7.5, 60), note(0, 7.5, 64) }));
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      rig.run(2 * kBeat);
      const bool heard = rig.tail(kBeat) > 0.01f;
      rig.canvas.setTransportPlaying(false);
      rig.run(1024);
      rig.canvas.setModuleNoteClip(ids[0], NoteClip{});
      rig.canvas.setTransportPlaying(true);
      rig.run(4 * kBeat); // the note-off may be delayed as the note was
      const bool sounds = rig.tail(kBeat) > 1.0e-4f;
      if (!heard)
         printf("  nothing heard behind %s\n", behind);
      return sounds || !heard;
   }

   void testStopAndStart()
   {
      bool ended = true;
      for (const char* behind : { "velocityscaler", "chorder", "arpeggiator", "notefilter", "noterouter", "capo", "notechance",
                                  "pitchbender", "notedelayer", "notehumanizer", "unstablepitch" })
      {
         const bool sounds = soundsAfterRestart(behind);
         if (sounds)
            printf("  a note through %s outlives a stop\n", behind);
         ended = ended && !sounds;
      }
      TEST("A note that sounds at a stop ends with the next start, whatever note module it went through", ended);
      TEST("...but one that is latched stays", soundsAfterRestart("notelatch"));

      // Sequencers that start over on a stop owe their note-offs too.
      Rig rig;
      const auto ids = rig.chain({ "notesequencer", "oscillator", "output" });
      rig.set(ids[0], "interval", 0.0f);
      rig.set(ids[0], "vel0", 1.0f);
      rig.set(ids[0], "len0", 1.0f);
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      rig.run(kBeat);
      const bool heard = rig.tail(kBeat / 2) > 0.01f;
      rig.canvas.setTransportPlaying(false);
      rig.run(1024);
      for (int step = 0; step < 16; ++step)
         rig.set(ids[0], ("vel" + std::to_string(step)).c_str(), 0.0f);
      rig.canvas.setTransportPlaying(true);
      rig.run(2 * kBeat);
      TEST("...and a sequencer's note ends as well", heard && rig.tail(kBeat) < 1.0e-4f);
   }

   /** Edits, modules coming and going and the transport at random; the MIDI output keeps the score. */
   void testRandomGraphEdits()
   {
      int faults = 0, stuck = 0, played = 0, loud = 0;
      for (unsigned seed = 0; seed < 24; ++seed)
      {
         std::mt19937 random(seed);
         const auto upTo = [&random](int n)
         {
            return static_cast<int>(random() % static_cast<unsigned>(n));
         };
         const auto notes = [&]()
         {
            std::vector<ClipNote> made;
            for (int i = upTo(24); i > 0; --i)
               made.push_back(note(upTo(960 * 4) / 960.0, (upTo(960) + 1) / 960.0, 40 + upTo(24)));
            return clipOf(1.0 + upTo(8) * 0.5, made);
         };
         Rig rig;
         const char* middles[] = { "velocityscaler", "notedelayer", "arpeggiator", "chorder" };
         const auto ids = rig.chain({ "noteclip", middles[seed % 4], "oscillator", "output" });
         rig.canvas.setModuleNoteClip(ids[0], notes());
         rig.set(ids[0], "launch", 0.0f);
         rig.canvas.clearUndoHistory(); // the chain stays whole
         rig.canvas.setTransportPlaying(true);
         rig.rewind();
         for (int s = 0; s < 220; ++s)
         {
            switch (upTo(14))
            {
               case 0:
               case 1:
               case 2:
               case 3:
                  rig.canvas.setModuleNoteClip(ids[0], notes());
                  break;
               case 4:
                  rig.canvas.setModuleEnabled(ids[0], upTo(4) != 0);
                  break;
               case 5:
                  rig.canvas.undo();
                  break;
               case 6:
                  rig.canvas.redo();
                  break;
               case 7:
                  rig.set(ids[0], "play", upTo(4) != 0 ? 1.0f : 0.0f);
                  break;
               case 8:
                  rig.set(ids[0], "launch", static_cast<float>(upTo(2)));
                  break;
               case 9:
                  rig.set(ids[0], "transpose", static_cast<float>(upTo(13) - 6));
                  break;
               case 10:
                  rig.canvas.setTransportPlaying(upTo(4) != 0);
                  break;
               case 11:
                  if (upTo(3) == 0)
                     rig.canvas.disconnectModules(ids[0], ids[1]);
                  break;
               case 12:
                  rig.canvas.connectModules(ids[0], 0, ids[1], 0);
                  break;
               default:
                  break;
            }
            rig.run(128 * (1 + upTo(30)), 128 << upTo(4));
         }
         // Everything off: whatever still sounds or is held now is stuck.
         rig.canvas.setTransportPlaying(true);
         rig.canvas.connectModules(ids[0], 0, ids[1], 0);
         rig.canvas.setModuleEnabled(ids[0], true);
         rig.canvas.setModuleNoteClip(ids[0], NoteClip{});
         rig.run(4 * kBeat);
         if (rig.midiFaults > rig.offsOfNothing || rig.midiHeld() || rig.tail(kBeat) > 1.0e-4f)
            printf("  seed %u (%s): %d faults, %d held, tail %g\n", seed, middles[seed % 4], rig.midiFaults, rig.midiHeld(), rig.tail(kBeat));
         faults += rig.midiFaults - rig.offsOfNothing;
         stuck += rig.midiHeld();
         loud += rig.tail(kBeat) > 1.0e-4f ? 1 : 0;
         played += rig.noteOns;
      }
      printf("  24 patches of 220 random steps: %d notes, %d faults, %d held, %d sounding\n", played, faults, stuck, loud);
      TEST("Random edits of the clip and the patch while it plays leave no note stuck", stuck == 0 && loud == 0 && played > 500);
      TEST("...and start none twice", faults == 0);
   }

   /** A song-like patch: a clip through a synth, a second one with swing and a region through another. */
   std::vector<int> buildSong(Rig& rig)
   {
      const auto lead = rig.chain({ "noteclip", "fmsynth", "filter", "output" });
      const auto bass = rig.chain({ "noteclip", "karplusstrong" });
      rig.canvas.connectModules(bass[1], 0, lead[3], 0);
      const int lfo = rig.add("lfo");
      rig.canvas.connectModulation(lfo, 0, lead[2], "cutoff", 0.2f);
      std::mt19937 random(174);
      std::vector<ClipNote> notes;
      for (int i = 0; i < 90; ++i)
         notes.push_back(note(static_cast<double>(random() % 2880) / 360.0, static_cast<double>(random() % 500 + 20) / 480.0,
                              50 + static_cast<int>(random() % 30), static_cast<float>(random() % 100 + 27) / 127.0f));
      rig.canvas.setModuleNoteClip(lead[0], clipOf(8.0, notes));
      rig.canvas.setModuleNoteClip(bass[0], clipOf(6.0, { note(0, 0.5, 36), note(0.5, 0.5, 43), note(1.5, 1, 39), note(4, 1, 41) }));
      rig.set(bass[0], "start", 0.5f);
      rig.set(bass[0], "length", 3.0f);
      rig.set(bass[0], "swing", 0.6f);
      rig.set(bass[0], "transpose", 5.0f);
      rig.canvas.setTransportBPM(133.0f); // beats off the control grid
      return { lead[0], bass[0] };
   }

   void testExportIsLive()
   {
      constexpr double kSeconds = 6.0;
      constexpr int kFrames = static_cast<int>(kSeconds * kRate);
      Rig source;
      buildSong(source);
      std::vector<float> stereo;
      std::string error;
      TEST("A patch with clips exports", renderGraphOfflinePcm(source.canvas.liveAudioGraphSnapshot(), kSeconds, kRate, stereo, error));
      std::vector<float> exported;
      for (size_t i = 0; i + 1 < stereo.size(); i += 2)
         exported.push_back(stereo[i]);
      for (const int block : { 128, 512, 1024 })
      {
         Rig rig;
         buildSong(rig);
         rig.canvas.setTransportPlaying(true);
         rig.rewind();
         rig.run(kFrames, block);
         const int at = firstDifference(exported, rig.left);
         printf("  export against live at %d-frame blocks: first difference %d, peak %.3f\n", block, at, rig.peak(0, rig.left.size()));
         TEST("An export is what was heard, bit for bit", at == -1 && rig.peak(0, rig.left.size()) > 0.05f && exported.size() == rig.left.size());
      }
   }

   void testWorklet()
   {
      Rig rig;
      const auto clips = buildSong(rig);
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(rig.canvas.liveAudioGraphSnapshot(), wire);
      AudioGraphSnapshot decoded;
      std::string error;
      const bool crossed = decodeAudioGraphSnapshot(wire.data(), wire.size(), decoded, error);
      bool same = crossed && decoded.noteClips.size() == 2;
      for (size_t i = 0; same && i < 2; ++i)
      {
         const NoteClip& there = *decoded.noteClips[i].clip;
         const auto here = rig.canvas.moduleNoteClip(decoded.noteClips[i].moduleId);
         same = here && &there != here.get() && there.sameNotes(*here) && there.revision == here->revision;
      }
      TEST("Clips cross to the worklet as they are",
           same);

      bespoke_audio_init(kRate, 128);
      TEST("...and it takes them", bespoke_audio_apply_snapshot(wire.data(), static_cast<int>(wire.size()), 1) == 0);
      std::vector<float> left(128), right(128), heard;
      std::mt19937 random(9);
      size_t bytes = 0;
      bool applied = true;
      for (int b = 0; b < 1800; ++b)
      {
         if (b % 25 == 24)
         {
            NoteClip clip = *rig.canvas.moduleNoteClip(clips[b % 2]);
            for (int i = 0; i < 6; ++i)
               clip.notes[random() % clip.notes.size()].pitch = static_cast<int16_t>(40 + random() % 40);
            rig.canvas.setModuleNoteClip(clips[b % 2], clip);
            std::vector<uint8_t> update;
            applied = applied && encodeNoteClipUpdate(*rig.canvas.getAudioGraphSnapshot(), clips[b % 2], update) &&
                      bespoke_audio_apply_note_clip(update.data(), static_cast<int>(update.size())) == 0;
            bytes = std::max(bytes, update.size());
         }
         rig.run(128);
         bespoke_audio_process(left.data(), right.data(), 128, -1.0);
         heard.insert(heard.end(), left.begin(), left.end());
      }
      printf("  a clip edit is %zu bytes, a snapshot %zu\n", bytes, wire.size());
      TEST("The worklet follows edits of its clips and sounds the same, bit for bit", applied && firstDifference(rig.left, heard) == -1);

      std::vector<uint8_t> update;
      encodeNoteClipUpdate(*rig.canvas.getAudioGraphSnapshot(), clips[0], update);
      bool refused = true;
      for (size_t length = 0; length < update.size(); length += 1 + length / 7)
         refused = refused && bespoke_audio_apply_note_clip(update.data(), static_cast<int>(length)) == -1;
      TEST("A truncated edit is refused", refused && std::string(bespoke_audio_last_error()).size() > 0);
      TEST("A module without a clip has nothing to send", !encodeNoteClipUpdate(*rig.canvas.getAudioGraphSnapshot(), 1, update));

      // An edit made for a graph the worklet does not have yet.
      rig.add("gain");
      rig.canvas.setModuleNoteClip(clips[0], clipOf(4.0, { note(0, 1, 60) }));
      encodeNoteClipUpdate(*rig.canvas.getAudioGraphSnapshot(), clips[0], update);
      TEST("An edit that overtakes its snapshot is skipped, not an error",
           bespoke_audio_apply_note_clip(update.data(), static_cast<int>(update.size())) == 0);
      for (int b = 0; b < 8; ++b)
         bespoke_audio_process(left.data(), right.data(), 128, -1.0);
   }

   void testHostileWire()
   {
      Rig rig;
      const int clip = rig.add("noteclip");
      rig.canvas.setModuleNoteClip(clip, clipOf(4.0, { note(0, 1, 60), note(1, 1, 62), note(2, 1, 64) }));
      const AudioGraphSnapshot good = *rig.canvas.getAudioGraphSnapshot();
      const auto refused = [&](const std::function<void(NoteClip&)>& forge)
      {
         AudioGraphSnapshot bad = good;
         NoteClip forged = *bad.noteClips[0].clip;
         forge(forged);
         bad.noteClips[0].clip = std::make_shared<const NoteClip>(forged);
         std::vector<uint8_t> wire;
         encodeAudioGraphSnapshot(bad, wire);
         AudioGraphSnapshot out;
         std::string error;
         std::vector<uint8_t> update;
         encodeNoteClipUpdate(bad, clip, update);
         NoteClipUpdate decoded;
         return !decodeAudioGraphSnapshot(wire.data(), wire.size(), out, error) && !error.empty() &&
                !decodeNoteClipUpdate(update.data(), update.size(), decoded, error);
      };
      TEST("A forged clip is refused: unsorted", refused([](NoteClip& c)
                                                         {
                                                            std::swap(c.notes[0], c.notes[2]);
                                                         }));
      TEST("...a pitch off the keyboard", refused([](NoteClip& c)
                                                  {
                                                     c.notes[0].pitch = 128;
                                                  }));
      TEST("...an endless note", refused([](NoteClip& c)
                                         {
                                            c.notes[2].length = INFINITY;
                                         }));
      TEST("...a wrong longest note", refused([](NoteClip& c)
                                              {
                                                 c.maxNoteLength = 0.5;
                                              }));
      TEST("...no length", refused([](NoteClip& c)
                                   {
                                      c.length = 0.0;
                                   }));

      std::vector<uint8_t> wire;
      encodeAudioGraphSnapshot(good, wire);
      std::mt19937 random(3);
      int accepted = 0;
      for (int i = 0; i < 4000; ++i)
      {
         auto mutated = wire;
         for (int k = 0; k < 3; ++k)
            mutated[8 + random() % (mutated.size() - 8)] ^= static_cast<uint8_t>(1u << (random() % 8));
         AudioGraphSnapshot out;
         std::string error;
         if (!decodeAudioGraphSnapshot(mutated.data(), mutated.size(), out, error))
            continue;
         ++accepted;
         for (const GraphNoteClip& entry : out.noteClips)
         {
            if (!noteClipIsNormal(*entry.clip))
               accepted = -1000000;
         }
      }
      TEST("No flipped bit lets an unsound clip in", accepted >= 0);
   }

   void testUndoAndPatch()
   {
      Rig rig;
      const auto ids = rig.chain({ "noteclip", "oscillator", "output" });
      const int clip = ids[0];
      TEST("A new note clip is empty", rig.canvas.moduleNoteClip(clip) && rig.canvas.moduleNoteClip(clip)->notes.empty());
      const NoteClip first = clipOf(4.0, { note(0, 1, 60) });
      NoteClip second = clipOf(12.0, { note(0, 1.0 / 3.0, 60, 0.1f), note(7.0 / 3.0, 2, 67) });
      second.notes[1].expression = 0;
      second.expressions = { NoteExpression{ -2.0f, 0.5f, 0.0f } };
      second = *makeNoteClip(second);
      rig.canvas.setModuleNoteClip(clip, first);
      rig.canvas.setModuleNoteClip(clip, second);
      const uint64_t compiles = audioPlanCompileCount();
      TEST("An edit is one undo step", rig.canvas.undo() && rig.canvas.moduleNoteClip(clip)->sameNotes(first));
      TEST("...and redo brings it back", rig.canvas.redo() && rig.canvas.moduleNoteClip(clip)->sameNotes(second));
      TEST("...neither of which compiles the graph", audioPlanCompileCount() == compiles);

      std::string text;
      rig.canvas.getModuleStringProperty(clip, kNoteClipProperty, text);
      rig.canvas.undo();
      const int depth = rig.canvas.undoDepth();
      TEST("The clip can be set as text", rig.canvas.setModuleStringProperty(clip, kNoteClipProperty, text) &&
                                          rig.canvas.moduleNoteClip(clip)->sameNotes(second) && rig.canvas.undoDepth() == depth + 1);
      TEST("...which has to be one", !rig.canvas.setModuleStringProperty(clip, kNoteClipProperty, "{\"notes\":") &&
                                     rig.canvas.moduleNoteClip(clip)->sameNotes(second));

      rig.canvas.deleteModule(clip);
      rig.canvas.undo();
      TEST("Deleting the module and undoing that keeps the notes", rig.canvas.moduleNoteClip(clip) && rig.canvas.moduleNoteClip(clip)->sameNotes(second));
      const auto graph = rig.canvas.getAudioGraphSnapshot();
      TEST("...in the engine's graph too", graph->noteClips.size() == 1 && graph->noteClips[0].clip->sameNotes(second));

      rig.canvas.setSelection({ clip });
      const auto copies = rig.canvas.duplicateSelection();
      TEST("A duplicate has the same notes", copies.size() == 1 && rig.canvas.moduleNoteClip(copies[0])->sameNotes(second));
      rig.canvas.setModuleNoteClip(copies[0], first);
      TEST("...and they are its own", rig.canvas.moduleNoteClip(clip)->sameNotes(second));

      const std::string json = serializePatchState(rig.canvas.createStateSnapshot(), 0);
      ModuleCanvas::StateSnapshot loaded;
      int view = 0;
      std::string error;
      Rig fresh;
      const bool read = deserializePatchState(json, loaded, view, error) && fresh.canvas.applyStateSnapshot(loaded);
      const auto found = fresh.canvas.moduleIdsOfType("noteclip");
      int matches = 0;
      for (int id : found)
         matches += fresh.canvas.moduleNoteClip(id)->sameNotes(second) || fresh.canvas.moduleNoteClip(id)->sameNotes(first) ? 1 : 0;
      TEST("A patch keeps its clips", read && found.size() == 2 && matches == 2);
   }

   void testBudget()
   {
      Rig rig;
      const auto ids = rig.chain({ "noteclip", "gain", "output" }); // the player alone: nothing takes its notes
      std::mt19937 random(5000);
      std::vector<ClipNote> notes;
      for (int i = 0; i < 5000; ++i)
         notes.push_back(note(static_cast<double>(random() % 61440) / 960.0, static_cast<double>(random() % 3840 + 1) / 960.0,
                              static_cast<int>(random() % 128)));
      rig.canvas.setModuleNoteClip(ids[0], clipOf(64.0, notes));
      rig.set(ids[0], "swing", 0.5f);
      rig.canvas.setTransportPlaying(true);
      rig.rewind();
      const double periodMs = 1000.0 * 128 / kRate;
      const auto timed = [&](bool editing, double& p50, double& p99)
      {
         std::vector<double> times;
         for (int b = 0; b < (editing ? 500 : 3000); ++b)
         {
            if (editing)
            {
               notes[random() % notes.size()].pitch = static_cast<int16_t>(random() % 128);
               rig.canvas.setModuleNoteClip(ids[0], clipOf(64.0, notes));
            }
            const auto start = std::chrono::steady_clock::now();
            rig.run(128);
            times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
         }
         std::sort(times.begin(), times.end());
         p50 = times[times.size() / 2];
         p99 = times[times.size() * 99 / 100];
      };
      double p50 = 0.0, p99 = 0.0, editP50 = 0.0, editP99 = 0.0;
      timed(false, p50, p99);
      const int played = rig.noteOns;
      timed(true, editP50, editP99);
      const auto start = std::chrono::steady_clock::now();
      for (int i = 0; i < 50; ++i)
      {
         notes[random() % notes.size()].pitch = static_cast<int16_t>(random() % 128);
         rig.canvas.setModuleNoteClip(ids[0], clipOf(64.0, notes));
      }
      const double edit = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 50.0;
      printf("  5000 notes: block p50 %.4f ms, p99 %.4f ms; edited in every block %.4f / %.4f ms (period %.2f ms); an edit takes %.2f ms\n",
             p50, p99, editP50, editP99, periodMs, edit);
      printf("BESPOKE_PERF_JSON {\"bench\":\"note_clip_5000\",\"blockFrames\":128,\"p50Ms\":%.4f,\"p99Ms\":%.4f,\"editP99Ms\":%.4f}\n", p50, p99, editP99);
      TEST("A 5000-note clip plays", played > 500 && rig.midiFaults == 0);
#if !defined(BESPOKE_WASM_INSTRUMENTED_TESTS)
      TEST("...in a tenth of the block at most, edits included", p99 < periodMs * 0.1 && editP99 < periodMs * 0.1);
#endif
   }
}

void test_note_clip_graph()
{
   printf("\n=== Note clips in the engine (#174) ===\n");
   testEditIsLight();
   testNothingLeftBehind();
   testStopAndStart();
   testRandomGraphEdits();
   testExportIsLive();
   testWorklet();
   testHostileWire();
   testUndoAndPatch();
   testBudget();
}
