/**
 * BespokeSynth WASM - Note clips as text (patch JSON "extras")
 */

#include "BespokeWasm/NoteClip.h"
#include "BespokeWasm/WasmJson.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         /** `value` in few digits that read back exactly; `float`s need nine at most, doubles 17. */
         template <typename Number>
         void appendExact(std::string& out, Number value)
         {
            char text[40];
            for (const int digits : { 6, 9, 12, 15, 16, 17 })
            {
               std::snprintf(text, sizeof(text), "%.*g", digits, static_cast<double>(value));
               if (static_cast<Number>(std::strtod(text, nullptr)) == value)
                  break;
            }
            out += text;
         }

         constexpr size_t kNoteFields = 4; // start, length, pitch, velocity
         constexpr size_t kExpressionFields = 3; // bend, pressure, slide

         /** Adds the note `entry` describes, if it does. */
         void readNote(const json::JsonValue& entry, NoteClip& clip)
         {
            const auto& fields = entry.arrayValue;
            if (entry.type != json::JsonValue::Type::Array || fields.size() < kNoteFields)
               return;
            for (const json::JsonValue& field : fields)
            {
               if (field.type != json::JsonValue::Type::Number)
                  return;
            }
            const double pitch = fields[2].numberValue;
            if (!(pitch >= 0.0 && pitch <= 127.0))
               return;
            ClipNote note;
            note.start = fields[0].numberValue;
            note.length = fields[1].numberValue;
            note.pitch = static_cast<int16_t>(std::lround(pitch));
            note.velocity = json::saturateToFloat(fields[3].numberValue);
            if (fields.size() >= kNoteFields + kExpressionFields && clip.expressions.size() < kMaxClipNotes)
            {
               note.expression = static_cast<int16_t>(clip.expressions.size());
               clip.expressions.push_back({ json::saturateToFloat(fields[4].numberValue),
                                            json::saturateToFloat(fields[5].numberValue),
                                            json::saturateToFloat(fields[6].numberValue) });
            }
            clip.notes.push_back(note);
         }
      }

      std::string noteClipToText(const NoteClip& clip)
      {
         std::string out = "{\"length\":";
         appendExact(out, clip.length);
         out += ",\"notes\":[";
         bool first = true;
         for (const ClipNote& note : clip.notes)
         {
            out += first ? "[" : ",[";
            first = false;
            appendExact(out, note.start);
            out += ",";
            appendExact(out, note.length);
            out += "," + std::to_string(note.pitch) + ",";
            appendExact(out, note.velocity);
            if (note.expression >= 0 && static_cast<size_t>(note.expression) < clip.expressions.size())
            {
               const NoteExpression& expression = clip.expressions[static_cast<size_t>(note.expression)];
               for (const float value : { expression.pitchBend, expression.pressure, expression.slide })
               {
                  out += ",";
                  appendExact(out, value);
               }
            }
            out += "]";
         }
         return out + "]}";
      }

      bool noteClipFromText(const std::string& text, NoteClip& clip)
      {
         json::JsonValue root;
         std::string error;
         json::JsonParser parser(text);
         if (!parser.parse(root, error) || root.type != json::JsonValue::Type::Object)
            return false;
         const json::JsonValue* notes = root.get("notes");
         if (!notes || notes->type != json::JsonValue::Type::Array)
            return false;
         NoteClip read;
         read.length = json::numberOr(root.get("length"), kDefaultClipBeats);
         read.notes.reserve(notes->arrayValue.size());
         for (const json::JsonValue& entry : notes->arrayValue)
            readNote(entry, read);
         normalizeNoteClip(read);
         clip = std::move(read);
         return true;
      }

   } // namespace wasm
} // namespace bespoke
