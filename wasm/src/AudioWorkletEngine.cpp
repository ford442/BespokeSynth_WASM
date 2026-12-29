/**
 * BespokeSynth WASM - AudioWorklet engine C ABI (BespokeSynthWASM_audio only)
 *
 * Everything here runs on the AudioWorklet thread. bespoke_audio_process is the
 * real-time path; the other calls arrive between render quanta from the
 * processor's message handler (snapshots, samples, resets) and may allocate.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#include "BespokeWasm/AudioWorkletEngine.h"
#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioHealth.h"
#include "BespokeWasm/AudioRtGuard.h"
#include "BespokeWasm/InputAudioBus.h"
#include "BespokeWasm/LooperArena.h"
#include "BespokeWasm/MidiOutWire.h"
#include "BespokeWasm/ResourceLifetime.h"
#include "BespokeWasm/SampleStore.h"
#include "BespokeWasm/ScriptNoteQueue.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <emscripten.h>

using namespace bespoke::wasm;

namespace
{
   constexpr int kAudioHealthBackendWorkletWasm = 3;
   static_assert(kStatusSlotCount - kStatusBlockTimeHistogram == kAudioBlockTimeBuckets,
                 "status block carries the whole block-time histogram");

   /** Notes a Script worker sent straight to this engine and still holds (released on ScriptClear). */
   struct DirectScript
   {
      int moduleId = -1;
      /** Per pitch, as bespoke_script_note returns: 0 not held, 1 on the module's own cables, 2 played like a keyboard. */
      std::array<uint8_t, 128> route{};
      int held = 0;
      /** Latest start frame it asked for; its release note-offs go no earlier. */
      int64_t lastFrame = 0;
   };

   /** A sample arriving in chunks (bespoke_audio_begin_sample, bespoke_audio_append_sample). */
   struct IncomingSample
   {
      int id = -1;
      int channels = 0;
      int frames = 0;
      int sampleRate = 0;
      uint32_t generation = 0;
      std::vector<float> planar; // reserved whole when the transfer begins; chunks only copy
   };

   struct WorkletEngine
   {
      std::unique_ptr<AudioGraphEngine> engine;
      /** The graph processBlock reads; replaced whole when a snapshot is applied. */
      std::unique_ptr<AudioGraphSnapshot> graph;
      float sampleRate = 48000.0f;
      int maxBlock = 0;
      uint64_t snapshotCount = 0;
      /** The export Worker's instance (bespoke_audio_load_offline): no AudioWorklet, no live input. */
      bool offline = false;
      uint64_t directScriptNotes = 0;
      /** AudioContext frame of the next block (currentFrame after the last one). */
      int64_t nextFrame = 0;
      AudioThreadScope scope = AudioThreadScope::Unknown;
      std::array<DirectScript, kMaxScriptQueues> scripts{};
      std::string lastError;
      std::chrono::steady_clock::time_point lastCallback{};
      bool hasLastCallback = false;
      std::vector<IncomingSample> incoming;
      /** From the last prelude record: what that gesture's note-on, the next record or so, starts at. */
      NoteGesture prelude{};
   };

   void dropIncoming(WorkletEngine& w, int id)
   {
      w.incoming.erase(std::remove_if(w.incoming.begin(), w.incoming.end(),
                                      [id](const IncomingSample& sample)
                                      {
                                         return sample.id == id;
                                      }),
                       w.incoming.end());
   }

   WorkletEngine& worklet()
   {
      static WorkletEngine state;
      return state;
   }

   float floatFromBits(int32_t bits)
   {
      float value = 0.0f;
      std::memcpy(&value, &bits, sizeof(value));
      return value;
   }

   /** The frame whose low 32 bits are `low`, nearest the next block (records carry 32 bits). */
   int64_t unwrapFrame(const WorkletEngine& w, int32_t low)
   {
      const auto reference = static_cast<uint32_t>(static_cast<uint64_t>(w.nextFrame));
      const auto delta = static_cast<int32_t>(static_cast<uint32_t>(low) - reference);
      return w.nextFrame + delta;
   }

   double frameSeconds(const WorkletEngine& w, int64_t frame)
   {
      return frame > 0 ? static_cast<double>(frame) / static_cast<double>(w.sampleRate) : 0.0;
   }

   bool hasNoteCables(const AudioGraphSnapshot* graph, int moduleId)
   {
      if (!graph)
         return false;
      return std::any_of(graph->connections.begin(), graph->connections.end(),
                         [moduleId](const AudioGraphConnection& c)
                         {
                            return c.sourceModuleId == moduleId;
                         });
   }

   DirectScript* directScript(WorkletEngine& w, int moduleId, bool create)
   {
      DirectScript* free = nullptr;
      for (auto& script : w.scripts)
      {
         if (script.moduleId == moduleId)
            return &script;
         if (!free && script.moduleId < 0)
            free = &script;
      }
      if (!create || !free)
         return nullptr;
      *free = DirectScript{};
      free->moduleId = moduleId;
      return free;
   }

   /** Route 1 goes to the module's cables; route 2 plays like a keyboard (echoed to MIDI out). */
   void queueRouted(WorkletEngine& w, int moduleId, int route, int pitch, float velocity, bool on, double timestamp)
   {
      AudioGraphEngine::NoteMessage note;
      note.pitch = pitch;
      note.velocity = on ? velocity : 0.0f;
      note.isNoteOn = on;
      note.timestamp = timestamp;
      note.scriptModuleId = route == 1 ? moduleId : -1;
      note.echoMidiOut = route == 2;
      w.engine->queueNote(note);
   }

   /** Like bespoke_script_note, decided here: the engine's graph knows the module's cables. */
   void applyDirectScriptNote(WorkletEngine& w, int moduleId, int pitch, float velocity, bool on, int64_t frame)
   {
      const int cabledRoute = hasNoteCables(w.graph.get(), moduleId) ? 1 : 2;
      DirectScript* script = directScript(w, moduleId, on);
      int route = cabledRoute;
      if (script)
      {
         uint8_t& held = script->route[static_cast<size_t>(pitch)];
         // A note-off follows its note-on, even if the module was cabled in between.
         if (!on && held != 0)
            route = held;
         if (on && held == 0)
            ++script->held;
         else if (!on && held != 0)
            --script->held;
         held = on ? static_cast<uint8_t>(route) : 0;
         script->lastFrame = std::max(script->lastFrame, frame);
         if (script->held == 0)
            script->moduleId = -1;
      }
      ++w.directScriptNotes;
      queueRouted(w, moduleId, route, pitch, velocity, on, frameSeconds(w, frame));
   }

   /** The Script module stopped: everything it holds goes off after every note it already sent. */
   void releaseDirectScript(WorkletEngine& w, int moduleId)
   {
      DirectScript* script = directScript(w, moduleId, false);
      if (!script)
         return;
      const double at = script->lastFrame > w.nextFrame ? frameSeconds(w, script->lastFrame) : 0.0;
      for (int pitch = 0; pitch < 128; ++pitch)
      {
         const uint8_t route = script->route[static_cast<size_t>(pitch)];
         if (route != 0)
            queueRouted(w, moduleId, route, pitch, 0.0f, false, at);
      }
      *script = DirectScript{};
   }
}

extern "C" {

/** Wire ABI of this build; the host refuses to pair it with a UI module that differs. */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_wire_abi(void)
{
   return static_cast<int>(audioGraphWireAbi());
}

/** Sizes the engine for blocks up to `maxBlock` frames. Returns 0 on success. */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_init(int sampleRate, int maxBlock)
{
   auto& w = worklet();
   w.sampleRate = sampleRate > 0 ? static_cast<float>(sampleRate) : 48000.0f;
   w.maxBlock = std::max(128, std::min(maxBlock, AudioGraphEngine::kMaxBlockSize));
   w.engine = std::make_unique<AudioGraphEngine>();
   // Same arena sizing as the UI module's engine (bespoke_init).
   w.engine->prepareForBlock(AudioGraphEngine::kMaxBlockSize, 128, 32);
   // A fresh start: the new engine has no state for an earlier graph, so it waits for a snapshot.
   w.graph.reset();
   w.offline = false;
   w.snapshotCount = 0;
   w.hasLastCallback = false;
   w.nextFrame = 0;
   w.directScriptNotes = 0;
   w.scripts = {};
   w.incoming.clear();
   w.prelude = {};
   w.scope = currentAudioThreadScope();
   SampleStore::instance().setDeviceSampleRate(static_cast<int>(w.sampleRate));
   audioHealthReset();
   audioHealthSetBackend(kAudioHealthBackendWorkletWasm);
   resetAudioRtViolations();
   return 0;
}

/**
 * Applies a snapshot from the UI module (encodeAudioGraphSnapshot bytes): decode, size runtime
 * state for it, then swap it in. `reset` (a patch was loaded) first restarts the clock and drops
 * every module's runtime state, like the UI module's resetAudioGraphEngineForPatch. Returns 0, or
 * -1 with bespoke_audio_last_error set; a rejected snapshot leaves the previous graph playing.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_apply_snapshot(const unsigned char* bytes, int length, int reset)
{
   auto& w = worklet();
   if (!w.engine || length <= 0)
   {
      w.lastError = "engine not initialized";
      return -1;
   }
   auto next = std::make_unique<AudioGraphSnapshot>();
   if (!decodeAudioGraphSnapshot(bytes, static_cast<size_t>(length), *next, w.lastError))
      return -1;
   if (reset)
      w.engine->resetClock();
   w.engine->prepareRuntimeStates(*next);
   // Recordings live in this heap, so its arenas follow this heap's snapshots. Samples are
   // copies of the UI module's and only go when it evicts them (bespoke_audio_evict_sample).
   const WasmResourceRefs refs = collectSnapshotResources(*next);
   LooperArenaPool::instance().retainOnly(refs.looperModuleIds, next->generation);
   w.graph = std::move(next);
   ++w.snapshotCount;
   // The next block processes w.graph, so nothing older can reach the engine.
   collectUnusedResources(w.graph->generation);
   return 0;
}

/**
 * Applies the new notes of one module (encodeNoteClipUpdate bytes) to the graph that plays: nothing
 * else of it changes, and no state is prepared. Bytes for another graph than this one are skipped,
 * because a snapshot that has the clip is on its way. Returns 0, or -1 with bespoke_audio_last_error
 * set.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_apply_note_clip(const unsigned char* bytes, int length)
{
   auto& w = worklet();
   NoteClipUpdate update;
   if (!decodeNoteClipUpdate(bytes, static_cast<size_t>(std::max(0, length)), update, w.lastError))
      return -1;
   if (w.graph && w.graph->topology == update.topology &&
       replaceNoteClip(*w.graph, update.moduleId, std::move(update.clip)))
      w.graph->generation = update.generation;
   return 0;
}

/**
 * For an export (src/export/, in a plain Worker): takes a snapshot to render from beat 0 with a
 * silent input, after bespoke_audio_init and the sample adoptions. bespoke_audio_process then
 * renders consecutive blocks (blockFrame -1). Returns 0, or -1 with bespoke_audio_last_error set.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_load_offline(const unsigned char* bytes, int length)
{
   auto& w = worklet();
   if (!w.engine || length <= 0)
   {
      w.lastError = "engine not initialized";
      return -1;
   }
   auto next = std::make_unique<AudioGraphSnapshot>();
   if (!decodeAudioGraphSnapshot(bytes, static_cast<size_t>(length), *next, w.lastError) ||
       !prepareSnapshotForOffline(*next, w.lastError))
      return -1;
   w.offline = true;
   w.engine->setLiveInput(false);
   w.engine->prepareForBlock(AudioGraphEngine::kMaxBlockSize,
                             std::max(128, next->processPlan.bufferSlotCount + 4),
                             std::max(32, next->processPlan.modulationSlotCount + 2));
   w.engine->resetClock();
   w.engine->prepareRuntimeStates(*next);
   w.graph = std::move(next);
   return 0;
}

/** No new notes from here on: the export's tail (AudioGraphEngine::setTailMode). */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_set_tail_mode(int enabled)
{
   if (auto* engine = worklet().engine.get())
      engine->setTailMode(enabled != 0);
}

/**
 * Gives the offline graph the loop the looper `moduleId` holds in the UI module: `planar` is
 * `channels` planes of `frames` floats. Call after bespoke_audio_load_offline. Returns 0 on success.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_adopt_looper(int moduleId, int channels, int frames, const float* planar)
{
   if (channels < 1 || channels > 2 || frames <= 0 || frames > LooperArena::kMaxFrames || !planar)
      return -1;
   LooperArena* arena = LooperArenaPool::instance().find(moduleId);
   if (!arena)
      return -1;
   for (int ch = 0; ch < channels; ++ch)
      std::copy(planar + static_cast<size_t>(ch) * static_cast<size_t>(frames),
                planar + static_cast<size_t>(ch + 1) * static_cast<size_t>(frames), arena->plane(ch));
   arena->channels = channels;
   arena->loopLength = frames;
   arena->hasLoop = true;
   arena->state = 3; // playing from the top
   arena->playPos = 0;
   return 0;
}

EMSCRIPTEN_KEEPALIVE const char* bespoke_audio_last_error(void)
{
   return worklet().lastError.c_str();
}

/**
 * Takes a copy of a sample the UI module decoded, under the UI module's id and generation (so
 * SamplerParams::handle resolves here too). `planar` holds `channels` planes of `frames` floats,
 * already at the device rate. Returns 0 on success.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_adopt_sample(int id,
                                                    int channels,
                                                    int frames,
                                                    int sampleRate,
                                                    const float* planar,
                                                    int generation)
{
   if (id < 0 || channels < 1 || channels > 2 || frames <= 0 || !planar)
      return -1;
   std::vector<float> samples(planar, planar + static_cast<size_t>(channels) * static_cast<size_t>(frames));
   SampleStore::instance().adopt(
   id, std::make_shared<SampleBuffer>(std::move(samples), channels, sampleRate, std::string(), std::string()),
   static_cast<uint32_t>(generation));
   return 0;
}

/**
 * Starts taking sample `id` in chunks. The host sends a long sample as several messages, one
 * chunk each, so no single message holds the audio thread for long; the whole buffer is
 * reserved here and later chunks only copy. Replaces a transfer already running for `id`.
 * Returns 0, or -1 on bad arguments.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_begin_sample(int id, int channels, int frames, int sampleRate, int generation)
{
   if (id < 0 || channels < 1 || channels > 2 || frames <= 0)
      return -1;
   auto& w = worklet();
   dropIncoming(w, id);
   IncomingSample sample;
   sample.id = id;
   sample.channels = channels;
   sample.frames = frames;
   sample.sampleRate = sampleRate;
   sample.generation = static_cast<uint32_t>(generation);
   sample.planar.reserve(static_cast<size_t>(channels) * static_cast<size_t>(frames));
   w.incoming.push_back(std::move(sample));
   return 0;
}

/**
 * Appends `count` floats (planar: every frame of channel 0, then of channel 1) to the transfer of
 * sample `id` at `generation`. The last chunk adopts the sample, as bespoke_audio_adopt_sample
 * does. Returns the floats still expected (0: adopted), or -1 when no such transfer is running
 * or the chunk would run past its end (the transfer is dropped).
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_append_sample(int id, int generation, const float* data, int count)
{
   auto& w = worklet();
   auto it = std::find_if(w.incoming.begin(), w.incoming.end(),
                          [id, generation](const IncomingSample& sample)
                          {
                             return sample.id == id && sample.generation == static_cast<uint32_t>(generation);
                          });
   if (it == w.incoming.end() || !data || count < 0)
      return -1;
   const size_t total = static_cast<size_t>(it->channels) * static_cast<size_t>(it->frames);
   if (it->planar.size() + static_cast<size_t>(count) > total)
   {
      w.incoming.erase(it);
      return -1;
   }
   it->planar.insert(it->planar.end(), data, data + count);
   const size_t remaining = total - it->planar.size();
   if (remaining == 0)
   {
      SampleStore::instance().adopt(it->id,
                                    std::make_shared<SampleBuffer>(std::move(it->planar), it->channels, it->sampleRate,
                                                                   std::string(), std::string()),
                                    it->generation);
      w.incoming.erase(it);
   }
   return static_cast<int>(remaining);
}

/**
 * The UI module evicted sample `id`. The host posts this after the snapshot that stopped naming
 * it, and messages run between blocks, so the engine no longer reads it. A transfer still
 * arriving for it stops.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_evict_sample(int id)
{
   dropIncoming(worklet(), id);
   SampleStore::instance().evict(id);
}

/**
 * Applies `count` event records (AudioEngineEventType, kAudioEngineEventWords int32 each). Start
 * frames are read against the next block's frame (the last bespoke_audio_process).
 */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_apply_events(const int* words, int count)
{
   auto& w = worklet();
   if (!words || count <= 0)
      return;
   for (int i = 0; i < count; ++i)
   {
      const int* record = words + static_cast<size_t>(i) * kAudioEngineEventWords;
      const int noteId = (record[0] >> kAudioEngineNoteIdShift) & kMaxNoteId;
      switch (static_cast<AudioEngineEventType>(record[0] & kAudioEngineEventTypeMask))
      {
         case AudioEngineEventType::Note:
         {
            if (!w.engine)
               break;
            AudioGraphEngine::NoteMessage note;
            note.pitch = record[1] & 0x7f;
            note.channel = (record[1] >> 8) & 0x0f;
            note.isNoteOn = ((record[1] >> 12) & 1) != 0;
            note.velocity = note.isNoteOn ? std::max(0.0f, std::min(1.0f, floatFromBits(record[2]))) : 0.0f;
            if ((record[1] & kAudioEngineNoteTimed) != 0)
               note.timestamp = frameSeconds(w, unwrapFrame(w, record[3]));
            note.noteId = noteId;
            if (note.isNoteOn && noteId != 0 && w.prelude.noteId == noteId)
            {
               note.expression = w.prelude.expression;
               w.prelude = {};
            }
            w.engine->queueNote(note);
            break;
         }
         case AudioEngineEventType::Expression:
         {
            const NoteExpression expression =
            sanitizeExpression(unpackExpression(floatFromBits(record[1]), static_cast<uint32_t>(record[2])));
            if ((record[0] & kAudioEngineExpressionPrelude) != 0)
            {
               w.prelude = { noteId, expression };
               break;
            }
            if (!w.engine)
               break;
            AudioGraphEngine::NoteMessage note;
            note.noteId = noteId;
            note.expression = expression;
            note.isExpression = true;
            if ((record[0] & kAudioEngineExpressionTimed) != 0)
               note.timestamp = frameSeconds(w, unwrapFrame(w, record[3]));
            w.engine->queueNote(note);
            break;
         }
         case AudioEngineEventType::ScriptNote:
         {
            WasmNoteEvent note;
            note.pitch = record[2] & 0x7f;
            note.isNoteOn = ((record[2] >> 8) & 1) != 0;
            note.velocity = note.isNoteOn ? std::max(0.0f, std::min(1.0f, floatFromBits(record[3]))) : 0.0f;
            pushScriptNote(record[1], note);
            break;
         }
         case AudioEngineEventType::ScriptDirectNote:
         {
            if (!w.engine)
               break;
            const auto packed = static_cast<uint32_t>(record[1]);
            const int moduleId = static_cast<int>(packed & 0xFFFFF) - 1;
            if (moduleId < 0)
               break;
            const int pitch = static_cast<int>((packed >> 20) & 0x7f);
            const bool on = ((packed >> 27) & 1) != 0;
            const float velocity = std::max(0.0f, std::min(1.0f, floatFromBits(record[2])));
            const int64_t frame = (packed & kAudioEngineScriptDirectTimed) != 0 ? unwrapFrame(w, record[3]) : 0;
            applyDirectScriptNote(w, moduleId, pitch, velocity, on, frame);
            break;
         }
         case AudioEngineEventType::ScriptClear:
            clearScriptNotes(record[1]);
            if (w.engine)
               releaseDirectScript(w, record[1]);
            break;
         case AudioEngineEventType::ParamChange:
         {
            if (!w.engine)
               break;
            ParamChange change;
            change.moduleId = (record[1] & 0xFFFFF) - 1;
            change.paramId = static_cast<ParamId>((static_cast<uint32_t>(record[1]) >> 20) & 0xFFF);
            change.value = floatFromBits(record[2]);
            change.seq = static_cast<uint32_t>(record[3]);
            // Drops are counted in the engine's stats; the UI side republishes on its next edit.
            (void)w.engine->queueParamChange(change);
            break;
         }
         default:
            break;
      }
   }
}

/** Microphone frames (mono) for the Input module. */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_push_input(const float* frames, int count)
{
   InputAudioBus::instance().push(frames, count);
}

EMSCRIPTEN_KEEPALIVE void bespoke_audio_set_input_active(int active)
{
   InputAudioBus::instance().setCaptureActive(active != 0);
}

EMSCRIPTEN_KEEPALIVE void bespoke_audio_set_midi_out_capture(int enabled)
{
   if (auto* engine = worklet().engine.get())
      engine->setMidiOutCapture(enabled != 0);
}

/**
 * Renders one block into the planar `left`/`right` buffers (`frames` <= the init block size).
 * `blockFrame` is the AudioContext frame the block starts on (the worklet's currentFrame), the
 * clock timed notes are placed on; negative renders every note at the block start.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_process(float* left, float* right, int frames, double blockFrame)
{
   auto& w = worklet();
   if (!left || !right || frames <= 0)
      return;
   if (!w.engine || frames > w.maxBlock)
   {
      std::memset(left, 0, static_cast<size_t>(std::max(frames, 0)) * sizeof(float));
      std::memset(right, 0, static_cast<size_t>(std::max(frames, 0)) * sizeof(float));
      return;
   }
#if defined(BESPOKE_WASM_RT_COUNT)
   // Debug: this module exists to keep processBlock off the main thread.
   if (!w.offline && w.scope != AudioThreadScope::AudioWorklet)
      std::abort();
#endif

   const auto started = std::chrono::steady_clock::now();
   double intervalSeconds = 0.0;
   if (w.hasLastCallback)
      intervalSeconds = std::chrono::duration<double>(started - w.lastCallback).count();
   w.lastCallback = started;
   w.hasLastCallback = true;

   const bool clocked = blockFrame >= 0.0;
   const double hostTime = clocked ? blockFrame / static_cast<double>(w.sampleRate) : -1.0;
   float* channels[2] = { left, right };
   if (w.graph)
   {
      w.engine->processBlock(*w.graph, channels, 2, frames, w.sampleRate, hostTime);
   }
   else
   {
      std::memset(left, 0, static_cast<size_t>(frames) * sizeof(float));
      std::memset(right, 0, static_cast<size_t>(frames) * sizeof(float));
   }
   if (clocked)
      w.nextFrame = static_cast<int64_t>(blockFrame) + frames;

   const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
   audioHealthOnCallback(elapsed, static_cast<double>(frames) / w.sampleRate, intervalSeconds);
   audioHealthSetNoteDropCount(w.engine->noteDropCount());
}

/**
 * Pops up to `maxEvents` notes the graph played for the MIDI output into `out`, kMidiOutWords
 * int32 each (MidiOutWire.h), like the UI module's bespoke_drain_graph_notes.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_drain_midi_out(int* out, int maxEvents)
{
   auto& w = worklet();
   if (!out || maxEvents <= 0 || !w.engine)
      return 0;
   return drainMidiOutPacked(*w.engine, out, maxEvents);
}

/**
 * Pops up to `maxRecords` records of recording clips into `out`, kClipRecordWords int32 each
 * (ClipCapture.h). The processor asks for no more than its ring to the UI has room for.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_drain_clip_records(int* out, int maxRecords)
{
   auto& w = worklet();
   return w.engine ? w.engine->drainClipRecords(reinterpret_cast<ClipRecord*>(out), maxRecords) : 0;
}

/**
 * Recording stems: from the next block, the engine copies each listed module's main output into
 * a stem buffer (AudioGraphEngine::setStemTaps). Called from the processor's message handler when
 * a take starts (with the armed modules) and ends (count 0). Returns the taps set.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_set_stem_taps(const int* moduleIds, int count)
{
   auto& w = worklet();
   return w.engine ? w.engine->setStemTaps(moduleIds, count) : 0;
}

/** Stem `stem`, channel 0/1, of the last bespoke_audio_process block (planar floats); 0 when none. */
EMSCRIPTEN_KEEPALIVE const float* bespoke_audio_stem_buffer(int stem, int channel)
{
   auto& w = worklet();
   return w.engine ? w.engine->stemChannel(stem, channel) : nullptr;
}

/**
 * The engine's module taps (ModuleTaps.h), which the processor copies to the UI module;
 * 0 while no module is watched.
 */
EMSCRIPTEN_KEEPALIVE const unsigned char* bespoke_audio_tap_bus(void)
{
   auto& w = worklet();
   const TapBus* bus = w.engine ? w.engine->tapBus() : nullptr;
   if (!bus)
      return nullptr;
   for (const ModuleTap& tap : bus->taps)
   {
      if (tap.moduleId >= 0)
         return reinterpret_cast<const unsigned char*>(bus);
   }
   return nullptr;
}

EMSCRIPTEN_KEEPALIVE int bespoke_audio_tap_bus_bytes(void)
{
   return static_cast<int>(sizeof(TapBus));
}

/**
 * Live cables: from the next block the engine watches the listed outputs (`count` pairs of
 * moduleId, port; AudioGraphEngine::setSignalWatches). Called from the processor's message
 * handler, outside process(). Returns the number watched.
 */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_set_signal_watches(const int* pairs, int count)
{
   auto& w = worklet();
   if (!w.engine)
      return 0;
   static_assert(sizeof(SignalWatch) == 2 * sizeof(int));
   return w.engine->setSignalWatches(reinterpret_cast<const SignalWatch*>(pairs), pairs ? count : 0);
}

/** The engine's signal taps (SignalTaps.h), which the processor copies to the UI module; 0 before any watch. */
EMSCRIPTEN_KEEPALIVE const unsigned char* bespoke_audio_signal_bus(void)
{
   auto& w = worklet();
   return w.engine ? reinterpret_cast<const unsigned char*>(w.engine->signalTapBus()) : nullptr;
}

/** Bytes of the bus that hold its watched slots: what one publish copies (the header alone with none). */
EMSCRIPTEN_KEEPALIVE int bespoke_audio_signal_used_bytes(void)
{
   auto& w = worklet();
   const SignalTapBus* bus = w.engine ? w.engine->signalTapBus() : nullptr;
   return bus ? signalTapBusBytes(bus->count) : 0;
}

/**
 * Fills `count` AudioEngineStatusSlot values. Peaks are taken (reset) by this call, so the
 * host folds them into its own running maximum.
 */
EMSCRIPTEN_KEEPALIVE void bespoke_audio_read_status(double* out, int count)
{
   auto& w = worklet();
   if (!out || count <= 0)
      return;
   double status[kStatusSlotCount]{};
   const AudioHealthSnapshot health = audioHealthSnapshot();
   status[kStatusBeat] = w.engine ? w.engine->beatPosition() : 0.0;
   status[kStatusCallbackCount] = static_cast<double>(health.callbackCount);
   status[kStatusUnderrunCount] = static_cast<double>(health.underrunCount);
   status[kStatusLastProcessMs] = health.lastProcessTimeMs;
   status[kStatusMaxProcessMs] = health.maxProcessTimeMs;
   status[kStatusCpuLoad] = health.cpuLoad;
   status[kStatusLastIntervalMs] = health.lastCallbackIntervalMs;
   status[kStatusNoteDropCount] = static_cast<double>(health.noteDropCount);
   status[kStatusHeapBytes] = static_cast<double>(health.heapBytes);
   status[kStatusMidiOutDropCount] = w.engine ? static_cast<double>(w.engine->midiOutDropCount()) : 0.0;
   status[kStatusOutputPeakL] = w.engine ? w.engine->takeOutputPeak(0) : 0.0f;
   status[kStatusOutputPeakR] = w.engine ? w.engine->takeOutputPeak(1) : 0.0f;
   status[kStatusInputPeak] = InputAudioBus::instance().takePeak();
   status[kStatusSnapshotCount] = static_cast<double>(w.snapshotCount);
   if (w.engine)
   {
      const AudioGraphEngine::Stats stats = w.engine->stats();
      status[kStatusBpm] = w.engine->transportBpm();
      status[kStatusPlaying] = w.engine->transportPlaying() ? 1.0 : 0.0;
      status[kStatusTimedNotes] = static_cast<double>(stats.timedNotes);
      status[kStatusLateNotes] = static_cast<double>(stats.lateNotes);
      status[kStatusSplitBlocks] = static_cast<double>(stats.splitBlocks);
   }
   status[kStatusDirectScriptNotes] = static_cast<double>(w.directScriptNotes);
   const AudioRtViolations rt = audioRtViolations();
   status[kStatusRtAllocations] = static_cast<double>(rt.allocations);
   status[kStatusRtFrees] = static_cast<double>(rt.frees);
   status[kStatusRtLocks] = static_cast<double>(rt.locks);
   status[kStatusRtCountsAllocations] = rt.countsAllocations ? 1.0 : 0.0;
   status[kStatusEngineScope] = static_cast<double>(w.scope);
   for (int i = 0; i < kAudioBlockTimeBuckets; ++i)
      status[kStatusBlockTimeHistogram + i] = static_cast<double>(health.blockTimeHistogram[i]);
   std::memcpy(out, status, static_cast<size_t>(std::min(count, static_cast<int>(kStatusSlotCount))) * sizeof(double));
}

} // extern "C"
