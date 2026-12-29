// What the note clip tests share: a canvas and an engine wired as the app wires them.
#pragma once

#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/NoteClip.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace note_clip_rig
{
   using namespace bespoke::wasm;

   constexpr int kRate = 48000;
   constexpr int kMaxBlock = 1024;
   constexpr int kBeat = kRate / 2; // frames at 120 BPM

   inline ClipNote note(double start, double length, int pitch, float velocity = 0.8f)
   {
      ClipNote n;
      n.start = start;
      n.length = length;
      n.pitch = static_cast<int16_t>(pitch);
      n.velocity = velocity;
      return n;
   }

   inline NoteClip clipOf(double length, std::vector<ClipNote> notes)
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
   inline std::vector<std::vector<float>>& spareRecordings()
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
      bool pumping = true;
      std::vector<AudioGraphEngine::MidiOutNote>* sentNotes = nullptr; // where a test wants them listed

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

      /** A key at the input, in the next block. */
      void key(int pitch, bool down, int noteId = 0, NoteExpression expression = {}, float velocity = 0.8f)
      {
         AudioGraphEngine::NoteMessage message;
         message.pitch = pitch;
         message.velocity = down ? velocity : 0.0f;
         message.isNoteOn = down;
         message.noteId = noteId;
         message.expression = expression;
         engine.queueNote(message);
      }

      void express(int noteId, NoteExpression expression)
      {
         AudioGraphEngine::NoteMessage message;
         message.noteId = noteId;
         message.expression = expression;
         message.isExpression = true;
         engine.queueNote(message);
      }

      /** What the host does every few milliseconds: recorded notes go into their clips. */
      void pump()
      {
         ClipRecord records[256];
         int count = 0;
         while ((count = engine.drainClipRecords(records, 256)) > 0)
            canvas.applyClipRecords(records, count);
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
            if (pumping)
               pump();
            left.insert(left.end(), l, l + n);
            frames -= n;
            AudioGraphEngine::MidiOutNote out[512];
            const int count = engine.drainMidiOut(out, 512);
            if (sentNotes)
               sentNotes->insert(sentNotes->end(), out, out + count);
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

   inline int firstDifference(const std::vector<float>& a, const std::vector<float>& b)
   {
      for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
      {
         if (a[i] != b[i])
            return static_cast<int>(i);
      }
      return -1;
   }
}
