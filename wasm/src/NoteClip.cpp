/**
 * BespokeSynth WASM - Note clips: limits and normal form
 */

#include "BespokeWasm/NoteClip.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         bool noteBefore(const ClipNote& a, const ClipNote& b)
         {
            return a.start < b.start || (a.start == b.start && a.pitch < b.pitch);
         }

         /** False for a note no clip can hold; the rest is clamped. */
         bool cleanNote(ClipNote& note)
         {
            if (!std::isfinite(note.start) || !std::isfinite(note.length) || !std::isfinite(note.velocity) ||
                note.start < 0.0 || note.start > kMaxClipBeats - kMinClipNoteBeats || note.pitch < 0 ||
                note.pitch > 127 || !(note.velocity > 0.0f))
               return false;
            note.start += 0.0; // -0 reads back as 0
            note.length = std::max(kMinClipNoteBeats, std::min(note.length, kMaxClipBeats - note.start));
            note.velocity = std::min(note.velocity, 1.0f);
            return true;
         }

         double longestNote(const NoteClip& clip)
         {
            double longest = 0.0;
            for (const ClipNote& note : clip.notes)
               longest = std::max(longest, note.length);
            return longest;
         }
      }

      void normalizeNoteClip(NoteClip& clip)
      {
         clip.length = std::isfinite(clip.length) && clip.length > 0.0
                       ? std::clamp(clip.length, kMinClipBeats, kMaxClipBeats)
                       : kDefaultClipBeats;
         size_t kept = 0;
         for (ClipNote note : clip.notes)
         {
            if (cleanNote(note))
               clip.notes[kept++] = note;
         }
         clip.notes.resize(kept);
         std::stable_sort(clip.notes.begin(), clip.notes.end(), noteBefore);
         if (clip.notes.size() > kMaxClipNotes)
            clip.notes.resize(kMaxClipNotes);
         std::vector<NoteExpression> expressions;
         for (ClipNote& note : clip.notes)
         {
            if (note.expression < 0 || static_cast<size_t>(note.expression) >= clip.expressions.size())
            {
               note.expression = -1;
               continue;
            }
            const NoteExpression expression = sanitizeExpression(clip.expressions[static_cast<size_t>(note.expression)]);
            note.expression = static_cast<int16_t>(expressions.size());
            expressions.push_back(expression);
         }
         clip.expressions = std::move(expressions);
         clip.maxNoteLength = longestNote(clip);
      }

      bool noteClipIsNormal(const NoteClip& clip)
      {
         if (!std::isfinite(clip.length) || clip.length < kMinClipBeats || clip.length > kMaxClipBeats ||
             clip.notes.size() > kMaxClipNotes || clip.maxNoteLength != longestNote(clip) ||
             !std::is_sorted(clip.notes.begin(), clip.notes.end(), noteBefore))
            return false;
         size_t expressions = 0;
         for (const ClipNote& note : clip.notes)
         {
            ClipNote clean = note;
            if (!cleanNote(clean) || !(clean == note))
               return false;
            if (note.expression != -1 && static_cast<size_t>(note.expression) != expressions++)
               return false;
         }
         return expressions == clip.expressions.size() &&
                std::all_of(clip.expressions.begin(), clip.expressions.end(), [](const NoteExpression& expression)
                            {
                               return sanitizeExpression(expression) == expression;
                            });
      }

      std::shared_ptr<const NoteClip> makeNoteClip(NoteClip clip)
      {
         static std::atomic<uint32_t> sRevision{ 0 };
         normalizeNoteClip(clip);
         do
         {
            clip.revision = sRevision.fetch_add(1, std::memory_order_relaxed) + 1u;
         } while (clip.revision == 0); // 0: no clip
         return std::make_shared<const NoteClip>(std::move(clip));
      }

      size_t firstClipNoteFrom(const NoteClip& clip, double beat)
      {
         const auto it = std::lower_bound(clip.notes.begin(), clip.notes.end(), beat, [](const ClipNote& note, double at)
                                          {
                                             return note.start < at;
                                          });
         return static_cast<size_t>(it - clip.notes.begin());
      }

   } // namespace wasm
} // namespace bespoke
