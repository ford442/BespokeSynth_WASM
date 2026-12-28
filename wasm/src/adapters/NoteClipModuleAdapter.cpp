/**
 * BespokeSynth WASM - Note clip player adapter implementation
 */

#include "BespokeWasm/adapters/NoteClipModuleAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kSwingGrids[] = { "1/8", "1/16" };
         constexpr const char* kLaunches[] = { "Now", "Beat", "Bar", "2 bars", "4 bars" };
         constexpr double kLaunchBeats[] = { 0.0, 1.0, kBeatsPerMeasure, 2.0 * kBeatsPerMeasure, 4.0 * kBeatsPerMeasure };
         constexpr float kMaxRegionBeats = 1024.0f;

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "play", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .kind = ParamKind::Bool, .offset = offsetof(NoteClipParams, play), .flags = kParamClamp, .label = "Play" },
            { .id = 1, .name = "loop", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 1.0f, .kind = ParamKind::Bool, .offset = offsetof(NoteClipParams, loop), .flags = kParamClamp, .label = "Loop" },
            { .id = 2, .name = "start", .minValue = 0.0f, .maxValue = kMaxRegionBeats, .defaultValue = 0.0f, .kind = ParamKind::Float, .offset = offsetof(NoteClipParams, start), .flags = kParamClamp, .label = "Start (beats)", .display = ParamDisplay::Decimal },
            { .id = 3, .name = "length", .minValue = 0.0f, .maxValue = kMaxRegionBeats, .defaultValue = 0.0f, .kind = ParamKind::Float, .offset = offsetof(NoteClipParams, length), .flags = kParamClamp, .label = "Length (0: all)", .display = ParamDisplay::Decimal },
            { .id = 4, .name = "transpose", .minValue = -48.0f, .maxValue = 48.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteClipParams, transpose), .flags = kParamClamp, .label = "Transpose" },
            { .id = 5, .name = "swing", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::Float, .offset = offsetof(NoteClipParams, swing), .flags = kParamClamp, .label = "Swing" },
            { .id = 6, .name = "swingGrid", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteClipParams, swingGrid), .flags = kParamClamp, .label = "Swing grid", .choices = kSwingGrids },
            { .id = 7, .name = "launch", .minValue = 0.0f, .maxValue = 4.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(NoteClipParams, launch), .flags = kParamClamp, .label = "Launch", .choices = kLaunches },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Note, "Out" } };

         using Region = NoteClipState::Region;
         constexpr double kNever = NoteClipState::kNever;
         /** Pieces follow each other exactly: a larger gap is a jump of the transport. */
         constexpr double kJumpBeats = 1.0e-6;

         /** A slider's beats in double, on the 960th they stand for (a float cannot hold a triplet). */
         double beatsOf(float value)
         {
            return std::round(static_cast<double>(value) * 960.0) / 960.0;
         }

         /**
          * Swing: the first step of each pair of grid steps gets longer and the second shorter (1 makes
          * them 3:1), and what lies inside a step moves with it. An uneven end of the region has no
          * pair and stays straight. `x` counts from the region's start.
          */
         double swung(const Region& region, double x)
         {
            const double pair = 2.0 * region.grid;
            const double base = std::floor(x / pair) * pair;
            if (region.swing <= 0.0 || base + pair > region.length + kBeatSlack)
               return x;
            const double into = x - base;
            const double stretch = 0.5 * region.swing;
            return into < region.grid ? base + into * (1.0 + stretch)
                                      : base + region.grid * (1.0 + stretch) + (into - region.grid) * (1.0 - stretch);
         }

         double unswung(const Region& region, double x)
         {
            const double pair = 2.0 * region.grid;
            const double base = std::floor(x / pair) * pair;
            if (region.swing <= 0.0 || base + pair > region.length + kBeatSlack)
               return x;
            const double into = x - base;
            const double stretch = 0.5 * region.swing;
            const double first = region.grid * (1.0 + stretch);
            return into < first ? base + into / (1.0 + stretch) : base + region.grid + (into - first) / (1.0 - stretch);
         }

         /** Where the transport is in the region. */
         struct Place
         {
            bool inside = false; // false before the launch and after a clip that does not loop
            long long pass = 0;
            double x = 0.0; // beats into the pass, as they sound (swung)
         };

         Place placeAt(const NoteClipState& state, double beat)
         {
            Place place;
            const Region& region = state.region;
            const double since = beat - state.launchBeat;
            if (!state.running || region.length <= 0.0 || since < -kBeatSlack)
               return place;
            place.pass = region.loop ? std::max(0ll, static_cast<long long>(std::floor((since + kBeatSlack) / region.length))) : 0;
            place.x = std::max(0.0, since - static_cast<double>(place.pass) * region.length);
            place.inside = region.loop || place.x < region.length - kBeatSlack;
            return place;
         }

         /** Plays one piece of the transport. */
         class ClipPlayer
         {
         public:
            ClipPlayer(NoteClipState& state, const NoteClipParams& params, NoteWriter& writer)
            : mState(state)
            , mParams(params)
            , mClip(params.clip)
            , mWriter(writer)
            {
            }

            /** Takes over what changed since the last piece: the transport, Play, the controls, the clip. */
            void begin(double now)
            {
               const Region region = NoteClipModuleAdapter::regionOf(mParams, mClip);
               const uint32_t revision = mClip ? mClip->revision : 0;
               if (!mState.started)
               {
                  // The transport started (its beat 0 is every clip's), or the module is new.
                  mState.started = true;
                  mState.running = mState.playSeen = mParams.play;
                  mState.launchBeat = 0.0;
                  mState.stopBeat = kNever;
                  mState.region = region;
                  mState.revision = revision;
                  seek(now);
                  return;
               }

               bool lost = false; // the cursor does not know the next note
               if (std::fabs(now - mState.nextBeat) > kJumpBeats)
               {
                  endAllAt(now);
                  if (now < mState.launchBeat - kBeatSlack)
                     mState.launchBeat = 0.0;
                  if (mState.stopBeat != kNever)
                     mState.stopBeat = nextLaunch(now);
                  mState.playedTo = now;
                  lost = true;
               }

               bool resumed = false;
               if (mParams.play != mState.playSeen)
               {
                  mState.playSeen = mParams.play;
                  const Place place = placeAt(mState, now);
                  const bool waiting = mState.running && now < mState.launchBeat - kBeatSlack;
                  if (mParams.play && place.inside)
                  {
                     // Back on before the stop came: the notes it was to cut go on.
                     mState.stopBeat = kNever;
                     resumed = true;
                  }
                  else if (mParams.play)
                  {
                     mState.running = true;
                     mState.launchBeat = nextLaunch(now);
                     mState.stopBeat = kNever;
                     mState.playedTo = now;
                     lost = true;
                  }
                  else if (waiting || !place.inside)
                  {
                     mState.running = false;
                  }
                  else
                  {
                     mState.stopBeat = nextLaunch(now);
                     endAllAt(mState.stopBeat);
                  }
               }

               const Region before = mState.region;
               const bool clipChanged = revision != mState.revision;
               if (clipChanged || resumed || !(region == before))
               {
                  // Loop went off: the pass under way is the last one.
                  if (before.loop && !region.loop)
                     mState.launchBeat += static_cast<double>(placeAt(mState, now).pass) * before.length;
                  mState.region = region;
                  mState.revision = revision;
                  settleVoices(now, clipChanged);
                  // Swing moves the notes but keeps their order, so the cursor stands: a control cable
                  // that sways it neither repeats a note nor skips one.
                  lost = lost || clipChanged || region.start != before.start || region.length != before.length ||
                         region.loop != before.loop;
               }
               if (lost)
                  seek(mState.playedTo);
            }

            /** Plays every note-off and note-on up to `limit`, leaving `reserve` events of the buffer free. */
            void playTo(double limit, int reserve)
            {
               int endPitch = firstToEnd();
               for (;;)
               {
                  double beat = kNever;
                  const ClipNote* note = nextNote(beat);
                  const double endBeat = endPitch >= 0 ? mState.voices[endPitch].end : kNever;
                  // A note ends before another starts on the same beat.
                  if (endPitch >= 0 && endBeat <= beat + kBeatSlack)
                  {
                     if (endBeat > limit || !hasRoom(1, reserve))
                        return;
                     endVoice(endPitch, endBeat);
                     endPitch = firstToEnd();
                     continue;
                  }
                  if (!note || beat > limit)
                     return;
                  const int pitch = note->pitch + mParams.transpose;
                  if (pitch < 0 || pitch > 127 || mState.held[pitch] > 0)
                  {
                     ++mState.note;
                     continue;
                  }
                  const double end = endBeatOf(note->end(), mState.pass);
                  NoteClipState::Voice& voice = mState.voices[pitch];
                  if (mState.sounding[pitch] && std::fabs(voice.start - beat) <= kBeatSlack)
                  {
                     // The same note twice: once, as long as the longer.
                     ++mState.note;
                     if (end > voice.end)
                     {
                        voice.end = end;
                        voice.noteEnd = note->end();
                        endPitch = firstToEnd();
                     }
                     continue;
                  }
                  if (!hasRoom(mState.sounding[pitch] ? 2 : 1, reserve))
                     return; // the cursor stays: it plays with the next piece
                  if (mState.sounding[pitch])
                     endVoice(pitch, beat);
                  mWriter.atBeat(beat);
                  mWriter.push(pitch, note->velocity, true);
                  voice = { beat, end, note->start, note->end(), note->pitch };
                  mState.sounding[pitch] = true;
                  ++mState.soundingCount;
                  ++mState.note;
                  endPitch = firstToEnd();
               }
            }

            void playInput(const WasmNoteEvent& in, double beat, int following)
            {
               const bool keyed = !isExpressionEvent(in) && !isPitchBendEvent(in) && in.pitch >= 0 && in.pitch < 128;
               if (keyed && in.isNoteOn)
               {
                  if (mState.sounding[in.pitch])
                  {
                     if (!hasRoom(2, following))
                        return; // the clip keeps the pitch
                     endVoice(in.pitch, beat); // the key takes it over
                  }
                  mState.held[in.pitch] = static_cast<uint8_t>(std::min(255, mState.held[in.pitch] + 1));
               }
               else if (keyed)
               {
                  if (mState.held[in.pitch] > 0)
                     --mState.held[in.pitch];
                  else if (mState.sounding[in.pitch])
                     return; // not the end of the clip's note: its key was never taken up
               }
               mWriter.at(in);
               mWriter.forward(in);
            }

            void finish(double beatEnd)
            {
               double beat = kNever;
               // A full buffer left notes behind: the next piece starts with them.
               mState.playedTo = nextNote(beat) && beat < beatEnd - kBeatSlack ? beat : beatEnd;
               if (mState.stopBeat <= beatEnd + kBeatSlack)
               {
                  mState.running = false;
                  mState.stopBeat = kNever;
               }
               const Place place = placeAt(mState, beatEnd);
               if (place.inside)
                  mState.position = mState.region.start + unswung(mState.region, place.x);
               mState.nextBeat = beatEnd;
            }

         private:
            bool hasRoom(int events, int reserve) const { return mWriter.count + events + reserve <= mWriter.max; }

            double nextLaunch(double now) const
            {
               const double beats = kLaunchBeats[std::clamp(mParams.launch, 0, 4)];
               return beats > 0.0 ? std::ceil((now - kBeatSlack) / beats) * beats : now;
            }

            /** Transport beat of clip beat `clipBeat` in `pass`, cut at the region's end and the stop. */
            double endBeatOf(double clipBeat, long long pass) const
            {
               const Region& region = mState.region;
               const double x = std::clamp(clipBeat - region.start, 0.0, region.length);
               return std::min(mState.stopBeat,
                               mState.launchBeat + static_cast<double>(pass) * region.length + swung(region, x));
            }

            /** The note the cursor is on and its beat, or null when nothing more comes. */
            const ClipNote* nextNote(double& beat)
            {
               const Region& region = mState.region;
               if (!mState.running || !mClip || region.length <= 0.0)
                  return nullptr;
               const double end = std::min(region.start + region.length, mClip->length) - kBeatSlack;
               if (mState.note >= mClip->notes.size() || mClip->notes[mState.note].start >= end)
               {
                  const size_t first = firstClipNoteFrom(*mClip, region.start - kBeatSlack);
                  if (!region.loop || first >= mClip->notes.size() || mClip->notes[first].start >= end)
                     return nullptr;
                  ++mState.pass;
                  mState.note = first;
               }
               const ClipNote& note = mClip->notes[mState.note];
               beat = mState.launchBeat + static_cast<double>(mState.pass) * region.length +
                      swung(region, std::max(0.0, note.start - region.start));
               if (beat < mState.stopBeat - kBeatSlack)
                  return &note;
               beat = kNever;
               return nullptr;
            }

            /** Puts the cursor on the first note at or after `beat`. */
            void seek(double beat)
            {
               mState.playedTo = beat;
               mState.pass = 0;
               mState.note = 0;
               const Region& region = mState.region;
               if (!mClip || region.length <= 0.0)
                  return;
               const double since = std::max(0.0, beat - mState.launchBeat);
               double x = since;
               if (region.loop)
               {
                  mState.pass = static_cast<long long>(std::floor(since / region.length));
                  x = std::max(0.0, since - static_cast<double>(mState.pass) * region.length);
               }
               // From a little before, then forward: rounding must not lose a note on the beat itself.
               const double from = x > 0.0 ? unswung(region, x) - 4.0 * kBeatSlack : 0.0;
               mState.note = firstClipNoteFrom(*mClip, region.start + std::max(-kBeatSlack, from));
               double noteBeat = kNever;
               while (nextNote(noteBeat) && noteBeat <= beat - kBeatSlack)
                  ++mState.note;
            }

            int firstToEnd() const
            {
               int first = -1;
               for (int pitch = 0; mState.soundingCount > 0 && pitch < 128; ++pitch)
               {
                  if (mState.sounding[pitch] && (first < 0 || mState.voices[pitch].end < mState.voices[first].end))
                     first = pitch;
               }
               return first;
            }

            void endVoice(int pitch, double beat)
            {
               mWriter.atBeat(beat);
               mWriter.push(pitch, 0.0f, false);
               mState.sounding[pitch] = false;
               --mState.soundingCount;
            }

            /** Every sounding note is due at `beat` at the latest. playTo sends the note-offs. */
            void endAllAt(double beat)
            {
               for (int pitch = 0; pitch < 128; ++pitch)
               {
                  if (mState.sounding[pitch])
                     mState.voices[pitch].end = std::min(mState.voices[pitch].end, beat);
               }
            }

            /**
             * The clip or its region changed under the sounding notes: one that is still under the
             * playhead sounds on, to its new end; the others end now.
             */
            void settleVoices(double now, bool clipChanged)
            {
               if (mState.soundingCount == 0)
                  return;
               const Region& region = mState.region;
               const Place place = placeAt(mState, now);
               if (!mClip || !place.inside)
               {
                  endAllAt(now);
                  return;
               }
               const double playhead = region.start + unswung(region, place.x);
               if (clipChanged)
                  findVoicesInClip(playhead);
               for (int pitch = 0; pitch < 128; ++pitch)
               {
                  NoteClipState::Voice& voice = mState.voices[pitch];
                  if (!mState.sounding[pitch] || voice.end <= now + kBeatSlack)
                     continue; // or due already
                  // A new swing may have put the playhead just before the note it has started.
                  const bool under = voice.noteStart <= playhead + region.grid && voice.noteEnd > playhead + kBeatSlack;
                  voice.end = under ? endBeatOf(voice.noteEnd, place.pass) : now;
               }
            }

            /**
             * Finds the note each voice plays in the new clip: the one that started where the voice's
             * did, else the latest of its pitch under the playhead. One walk over the notes that can
             * reach the playhead, whatever sounds.
             */
            void findVoicesInClip(double playhead)
            {
               int8_t firstVoice[128]; // by clip pitch; two after a transpose
               int8_t nextVoice[128];
               bool found[128] = {};
               bool exact[128] = {};
               std::memset(firstVoice, -1, sizeof(firstVoice));
               for (int pitch = 0; pitch < 128; ++pitch)
               {
                  if (!mState.sounding[pitch])
                     continue;
                  int8_t& first = firstVoice[mState.voices[pitch].notePitch];
                  nextVoice[pitch] = first;
                  first = static_cast<int8_t>(pitch);
               }
               for (size_t i = firstClipNoteFrom(*mClip, playhead + kBeatSlack); i > 0; --i)
               {
                  const ClipNote& note = mClip->notes[i - 1];
                  if (note.start < playhead - mClip->maxNoteLength - kBeatSlack)
                     break;
                  if (note.end() <= playhead + kBeatSlack)
                     continue;
                  for (int pitch = firstVoice[note.pitch]; pitch >= 0; pitch = nextVoice[pitch])
                  {
                     NoteClipState::Voice& voice = mState.voices[pitch];
                     const bool same = !exact[pitch] && note.start == voice.noteStart;
                     if (found[pitch] && !same)
                        continue;
                     found[pitch] = true;
                     exact[pitch] = exact[pitch] || same;
                     voice.noteEnd = note.end();
                     if (!same)
                        mFoundStart[pitch] = note.start;
                  }
               }
               for (int pitch = 0; pitch < 128; ++pitch)
               {
                  NoteClipState::Voice& voice = mState.voices[pitch];
                  if (!mState.sounding[pitch] || exact[pitch])
                     continue;
                  if (found[pitch])
                     voice.noteStart = mFoundStart[pitch];
                  else
                     voice.noteEnd = -1.0; // gone: it is under no playhead
               }
            }

            NoteClipState& mState;
            const NoteClipParams& mParams;
            const NoteClip* mClip;
            NoteWriter& mWriter;
            double mFoundStart[128];
         };
      }

      ParamTable NoteClipModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> NoteClipModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> NoteClipModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void NoteClipModuleAdapter::rebindParams(int moduleId, void* params) const
      {
         (void)moduleId;
         paramsOf(params).clip = nullptr;
      }

      NoteClipState::Region NoteClipModuleAdapter::regionOf(const NoteClipParams& params, const NoteClip* clip)
      {
         NoteClipState::Region region;
         region.start = beatsOf(params.start);
         region.swing = std::clamp(static_cast<double>(params.swing), 0.0, 1.0);
         region.grid = params.swingGrid == 1 ? 0.25 : 0.5;
         region.loop = params.loop;
         if (!clip)
            return region;
         if (params.length > 0.0f)
            region.length = std::max(kMinClipBeats, beatsOf(params.length));
         else if (clip->length - region.start >= kMinClipBeats)
            region.length = clip->length - region.start;
         return region;
      }

      void NoteClipModuleAdapter::processNotes(void* runtimeState,
                                               const void* paramsPtr,
                                               const WasmNoteProcessBlock& block,
                                               WasmNoteEvent* outNotes,
                                               int maxNotes,
                                               int& outCount) const
      {
         NoteWriter writer(outNotes, maxNotes, outCount);
         if (!runtimeState || !paramsPtr || !writer.valid())
            return;
         ClipPlayer player(stateOf(runtimeState), paramsOf(paramsPtr), writer);
         player.begin(block.beatStart);
         for (int n = 0; n < block.noteCount; ++n)
         {
            const double beat = noteBeat(block, block.notes[n]);
            // The input always has room for its own events.
            player.playTo(beat, block.noteCount - n);
            player.playInput(block.notes[n], beat, block.noteCount - n - 1);
         }
         player.playTo(block.beatEnd - kBeatSlack, 0);
         player.finish(block.beatEnd);
      }

      bool NoteClipModuleAdapter::stopRuntimeState(void* runtimeState) const
      {
         auto& state = stateOf(runtimeState);
         // What still sounds is ended at beat 0, where the transport starts again.
         for (int pitch = 0; pitch < 128; ++pitch)
         {
            if (state.sounding[pitch])
               state.voices[pitch].end = 0.0;
            state.held[pitch] = 0;
         }
         state.started = false;
         state.running = false;
         state.position = 0.0;
         return true;
      }

      void NoteClipModuleAdapter::writeTapData(const void* runtimeState, const void* paramsPtr, uint8_t* data) const
      {
         (void)paramsPtr;
         if (!runtimeState)
            return;
         const auto& state = *static_cast<const NoteClipState*>(runtimeState);
         NoteClipTap tap;
         tap.phase = NoteClipTap::Stopped;
         if (state.running && state.nextBeat < state.launchBeat - kBeatSlack)
            tap.phase = NoteClipTap::Waiting;
         else if (placeAt(state, state.nextBeat).inside)
            tap.phase = state.stopBeat != kNever ? NoteClipTap::Ending : NoteClipTap::Playing;
         tap.position = static_cast<float>(state.position);
         std::memcpy(data, &tap, sizeof(tap));
      }

      float NoteClipModuleAdapter::tapPhase(const void* runtimeState, const void* params, double beat) const
      {
         (void)params;
         if (!runtimeState)
            return -1.0f;
         const auto& state = *static_cast<const NoteClipState*>(runtimeState);
         const Place place = placeAt(state, beat);
         return place.inside ? static_cast<float>(std::min(1.0, place.x / state.region.length)) : -1.0f;
      }

      BESPOKE_REGISTER_MODULE(NoteClipModuleAdapter);
   } // namespace wasm
} // namespace bespoke
