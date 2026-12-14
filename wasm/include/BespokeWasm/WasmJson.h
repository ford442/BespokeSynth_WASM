/**
 * BespokeSynth WASM - Small JSON reader shared by patch I/O, module help and desktop import
 *
 * A DOM parser (objects as std::map, numbers as double) plus the lookup helpers the
 * loaders use. UI thread only; it allocates freely.
 *
 * It never throws: only TuningTable.cpp is built with exception support, so a thrown
 * std::invalid_argument would surface as an uncaught WebAssembly.Exception. Numbers are
 * validated against the JSON grammar and converted with strtod (checked for overflow).
 * Documents are bounded (nesting depth and node count), so a hostile file fails with an
 * error instead of exhausting the stack or the heap. The writer helpers (escapeJson,
 * appendNumber) only ever emit valid JSON: no inf/nan and no raw control characters.
 *
 * Copyright (C) 2024
 * Licensed under GNU GPL v3
 */

#pragma once

#include <cctype>
#include <cerrno>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace bespoke
{
   namespace wasm
   {
      namespace json
      {
         struct JsonValue
         {
            enum class Type
            {
               Null,
               Bool,
               Number,
               String,
               Array,
               Object
            };

            Type type = Type::Null;
            bool boolValue = false;
            double numberValue = 0.0;
            std::string stringValue;
            std::vector<JsonValue> arrayValue;
            std::map<std::string, JsonValue> objectValue;

            const JsonValue* get(const std::string& key) const
            {
               auto it = objectValue.find(key);
               return it == objectValue.end() ? nullptr : &it->second;
            }
         };

         /** Limits that keep a hostile document from exhausting the stack or the heap. */
         constexpr int kMaxJsonDepth = 64;
         /** A JsonValue is ~140 bytes, so this caps one parsed document near 70 MB. */
         constexpr size_t kMaxJsonNodes = 500000;

         class JsonParser
         {
         public:
            /** The limits are parameters so tests can hit them without building a 70 MB document. */
            explicit JsonParser(const std::string& text, int maxDepth = kMaxJsonDepth, size_t maxNodes = kMaxJsonNodes)
            : mText(text)
            , mMaxDepth(maxDepth)
            , mMaxNodes(maxNodes)
            {
            }
            /** The parser keeps a reference to the text: a temporary would dangle before parse(). */
            JsonParser(std::string&&, int = kMaxJsonDepth, size_t = kMaxJsonNodes) = delete;

            bool parse(JsonValue& out, std::string& error)
            {
               // A UTF-8 byte order mark is not part of the document.
               if (mText.compare(0, 3, "\xEF\xBB\xBF") == 0)
                  mPos = 3;
               skipWhitespace();
               if (!parseValue(out, error))
                  return false;
               skipWhitespace();
               if (mPos != mText.size())
               {
                  error = "Unexpected trailing data";
                  return false;
               }
               return true;
            }

         private:
            /** Counts nesting for the lifetime of one object or array. */
            struct DepthScope
            {
               explicit DepthScope(int& depth)
               : mDepth(depth)
               {
                  ++mDepth;
               }
               ~DepthScope() { --mDepth; }
               DepthScope(const DepthScope&) = delete;
               DepthScope& operator=(const DepthScope&) = delete;
               int& mDepth;
            };

            void skipWhitespace()
            {
               while (mPos < mText.size() && std::isspace(static_cast<unsigned char>(mText[mPos])))
                  ++mPos;
            }

            bool consume(char expected)
            {
               skipWhitespace();
               if (mPos >= mText.size() || mText[mPos] != expected)
                  return false;
               ++mPos;
               return true;
            }

            bool parseValue(JsonValue& out, std::string& error)
            {
               skipWhitespace();
               if (mPos >= mText.size())
               {
                  error = "Unexpected end of JSON";
                  return false;
               }
               if (++mNodes > mMaxNodes)
               {
                  error = "JSON document is too large";
                  return false;
               }

               const char c = mText[mPos];
               if (c == '{')
                  return parseObject(out, error);
               if (c == '[')
                  return parseArray(out, error);
               if (c == '"')
                  return parseStringValue(out, error);
               if (c == '-' || std::isdigit(static_cast<unsigned char>(c)))
                  return parseNumber(out, error);
               if (mText.compare(mPos, 4, "true") == 0)
               {
                  mPos += 4;
                  out.type = JsonValue::Type::Bool;
                  out.boolValue = true;
                  return true;
               }
               if (mText.compare(mPos, 5, "false") == 0)
               {
                  mPos += 5;
                  out.type = JsonValue::Type::Bool;
                  out.boolValue = false;
                  return true;
               }
               if (mText.compare(mPos, 4, "null") == 0)
               {
                  mPos += 4;
                  out.type = JsonValue::Type::Null;
                  return true;
               }

               error = "Unexpected JSON token";
               return false;
            }

            bool parseObject(JsonValue& out, std::string& error)
            {
               if (mDepth >= mMaxDepth)
               {
                  error = "JSON is nested too deeply";
                  return false;
               }
               DepthScope scope(mDepth);
               if (!consume('{'))
                  return false;
               out.type = JsonValue::Type::Object;
               skipWhitespace();
               if (consume('}'))
                  return true;

               while (true)
               {
                  JsonValue key;
                  if (!parseStringValue(key, error))
                     return false;
                  if (!consume(':'))
                  {
                     error = "Expected ':' after object key";
                     return false;
                  }
                  JsonValue value;
                  if (!parseValue(value, error))
                     return false;
                  // Moved, not copied: a copy per nesting level made large patches quadratic in depth.
                  out.objectValue[std::move(key.stringValue)] = std::move(value);

                  if (consume('}'))
                     return true;
                  if (!consume(','))
                  {
                     error = "Expected ',' or '}' in object";
                     return false;
                  }
               }
            }

            bool parseArray(JsonValue& out, std::string& error)
            {
               if (mDepth >= mMaxDepth)
               {
                  error = "JSON is nested too deeply";
                  return false;
               }
               DepthScope scope(mDepth);
               if (!consume('['))
                  return false;
               out.type = JsonValue::Type::Array;
               skipWhitespace();
               if (consume(']'))
                  return true;

               while (true)
               {
                  JsonValue value;
                  if (!parseValue(value, error))
                     return false;
                  out.arrayValue.push_back(std::move(value));

                  if (consume(']'))
                     return true;
                  if (!consume(','))
                  {
                     error = "Expected ',' or ']' in array";
                     return false;
                  }
               }
            }

            static void appendUtf8(std::string& out, uint32_t codePoint)
            {
               if (codePoint < 0x80)
               {
                  out.push_back(static_cast<char>(codePoint));
               }
               else if (codePoint < 0x800)
               {
                  out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
                  out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
               }
               else if (codePoint < 0x10000)
               {
                  out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
                  out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                  out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
               }
               else
               {
                  out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
                  out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
                  out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                  out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
               }
            }

            bool parseHex4(uint32_t& value)
            {
               if (mPos + 4 > mText.size())
                  return false;
               uint32_t result = 0;
               for (int i = 0; i < 4; ++i)
               {
                  const char digit = mText[mPos + static_cast<size_t>(i)];
                  uint32_t nibble = 0;
                  if (digit >= '0' && digit <= '9')
                     nibble = static_cast<uint32_t>(digit - '0');
                  else if (digit >= 'a' && digit <= 'f')
                     nibble = static_cast<uint32_t>(digit - 'a' + 10);
                  else if (digit >= 'A' && digit <= 'F')
                     nibble = static_cast<uint32_t>(digit - 'A' + 10);
                  else
                     return false;
                  result = (result << 4) | nibble;
               }
               mPos += 4;
               value = result;
               return true;
            }

            /** After a \u escape: pairs surrogates; a lone surrogate becomes U+FFFD. */
            bool parseUnicodeEscape(std::string& out)
            {
               uint32_t codePoint = 0;
               if (!parseHex4(codePoint))
                  return false;
               if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
               {
                  uint32_t low = 0;
                  const size_t resume = mPos;
                  if (mPos + 1 < mText.size() && mText[mPos] == '\\' && mText[mPos + 1] == 'u')
                  {
                     mPos += 2;
                     if (parseHex4(low) && low >= 0xDC00 && low <= 0xDFFF)
                     {
                        codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                        appendUtf8(out, codePoint);
                        return true;
                     }
                  }
                  mPos = resume;
                  codePoint = 0xFFFD;
               }
               else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
               {
                  codePoint = 0xFFFD;
               }
               appendUtf8(out, codePoint);
               return true;
            }

            bool parseStringValue(JsonValue& out, std::string& error)
            {
               skipWhitespace();
               if (mPos >= mText.size() || mText[mPos] != '"')
               {
                  error = "Expected string";
                  return false;
               }
               ++mPos;
               out.type = JsonValue::Type::String;
               out.stringValue.clear();

               while (mPos < mText.size())
               {
                  // Raw control characters are tolerated: patches saved before escapeJson
                  // escaped them (Script code with a form feed, say) must keep loading.
                  const char c = mText[mPos++];
                  if (c == '"')
                     return true;
                  if (c != '\\')
                  {
                     out.stringValue.push_back(c);
                     continue;
                  }
                  if (mPos >= mText.size())
                  {
                     error = "Unterminated escape sequence";
                     return false;
                  }
                  const char esc = mText[mPos++];
                  switch (esc)
                  {
                     case '"':
                     case '\\':
                     case '/':
                        out.stringValue.push_back(esc);
                        break;
                     case 'b':
                        out.stringValue.push_back('\b');
                        break;
                     case 'f':
                        out.stringValue.push_back('\f');
                        break;
                     case 'n':
                        out.stringValue.push_back('\n');
                        break;
                     case 'r':
                        out.stringValue.push_back('\r');
                        break;
                     case 't':
                        out.stringValue.push_back('\t');
                        break;
                     case 'u':
                        if (!parseUnicodeEscape(out.stringValue))
                        {
                           error = "Invalid \\u escape";
                           return false;
                        }
                        break;
                     default:
                        error = "Unsupported string escape";
                        return false;
                  }
               }

               error = "Unterminated string";
               return false;
            }

            bool skipDigits()
            {
               const size_t start = mPos;
               while (mPos < mText.size() && std::isdigit(static_cast<unsigned char>(mText[mPos])))
                  ++mPos;
               return mPos > start;
            }

            /** RFC 8259 number: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?, finite as a double. */
            bool parseNumber(JsonValue& out, std::string& error)
            {
               skipWhitespace();
               const size_t start = mPos;
               if (mPos < mText.size() && mText[mPos] == '-')
                  ++mPos;
               if (mPos < mText.size() && mText[mPos] == '0')
                  ++mPos;
               else if (!skipDigits())
               {
                  error = "Invalid number";
                  return false;
               }
               if (mPos < mText.size() && mText[mPos] == '.')
               {
                  ++mPos;
                  if (!skipDigits())
                  {
                     error = "Invalid number";
                     return false;
                  }
               }
               if (mPos < mText.size() && (mText[mPos] == 'e' || mText[mPos] == 'E'))
               {
                  ++mPos;
                  if (mPos < mText.size() && (mText[mPos] == '-' || mText[mPos] == '+'))
                     ++mPos;
                  if (!skipDigits())
                  {
                     error = "Invalid number";
                     return false;
                  }
               }

               // strtod, not std::stod: no exception to escape the load call. The token is already
               // validated, so what is left to reject is overflow ("1e999" parses to infinity).
               const std::string token = mText.substr(start, mPos - start);
               char* tokenEnd = nullptr;
               const double value = std::strtod(token.c_str(), &tokenEnd);
               if (tokenEnd != token.c_str() + token.size() || !std::isfinite(value))
               {
                  error = "Number out of range";
                  return false;
               }
               out.type = JsonValue::Type::Number;
               out.numberValue = value;
               return true;
            }

            const std::string& mText;
            size_t mPos = 0;
            const int mMaxDepth;
            const size_t mMaxNodes;
            int mDepth = 0;
            size_t mNodes = 0;
         };

         /** `value` as JSON string content: quotes, backslashes and every control character escaped. */
         inline std::string escapeJson(const std::string& value)
         {
            std::string out;
            out.reserve(value.size() + 8);
            for (const char c : value)
            {
               switch (c)
               {
                  case '"':
                     out += "\\\"";
                     break;
                  case '\\':
                     out += "\\\\";
                     break;
                  case '\b':
                     out += "\\b";
                     break;
                  case '\f':
                     out += "\\f";
                     break;
                  case '\n':
                     out += "\\n";
                     break;
                  case '\r':
                     out += "\\r";
                     break;
                  case '\t':
                     out += "\\t";
                     break;
                  default:
                     if (static_cast<unsigned char>(c) < 0x20)
                     {
                        char escaped[8];
                        std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                        out += escaped;
                     }
                     else
                     {
                        out.push_back(c);
                     }
                     break;
               }
            }
            return out;
         }

         /** `value` if finite, else `fallback`: JSON has no inf or nan. */
         inline double finiteOr(double value, double fallback)
         {
            return std::isfinite(value) ? value : fallback;
         }

         /**
          * Appends `value` as a JSON number with `decimals` places. A non-finite value is written as
          * `fallback` (itself forced finite), so a saved patch never holds "inf" or "nan".
          */
         inline void appendNumber(std::string& out, double value, int decimals = 6, double fallback = 0.0)
         {
            char buffer[400];
            const double safe = finiteOr(value, finiteOr(fallback, 0.0));
            const int written = std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, safe);
            if (written > 0 && static_cast<size_t>(written) < sizeof(buffer))
               out.append(buffer, static_cast<size_t>(written));
            else
               out += "0";
         }

         /** double to int, saturating; NaN is 0. A plain cast of an out-of-range double is undefined. */
         inline int saturateToInt(double value)
         {
            if (std::isnan(value))
               return 0;
            if (value >= static_cast<double>(INT_MAX))
               return INT_MAX;
            if (value <= static_cast<double>(INT_MIN))
               return INT_MIN;
            return static_cast<int>(value);
         }

         /** double to float, saturating at +-FLT_MAX instead of overflowing to infinity. */
         inline float saturateToFloat(double value)
         {
            if (std::isnan(value))
               return 0.0f;
            if (value >= static_cast<double>(FLT_MAX))
               return FLT_MAX;
            if (value <= -static_cast<double>(FLT_MAX))
               return -FLT_MAX;
            return static_cast<float>(value);
         }

         inline double numberOr(const JsonValue* value, double fallback)
         {
            return value && value->type == JsonValue::Type::Number ? value->numberValue : fallback;
         }

         inline float floatOr(const JsonValue* value, double fallback)
         {
            return saturateToFloat(numberOr(value, fallback));
         }

         inline bool boolOr(const JsonValue* value, bool fallback)
         {
            return value && value->type == JsonValue::Type::Bool ? value->boolValue : fallback;
         }

         inline std::string stringOr(const JsonValue* value, const std::string& fallback)
         {
            return value && value->type == JsonValue::Type::String ? value->stringValue : fallback;
         }

         inline int intOr(const JsonValue* value, int fallback)
         {
            return value && value->type == JsonValue::Type::Number ? saturateToInt(value->numberValue) : fallback;
         }

         inline const JsonValue* objectChild(const JsonValue* value, const std::string& key)
         {
            return value && value->type == JsonValue::Type::Object ? value->get(key) : nullptr;
         }

         inline int nestedIntOr(const JsonValue& object,
                                const std::string& objectKey,
                                const std::string& valueKey,
                                const std::string& flatKey,
                                int fallback)
         {
            if (const JsonValue* nested = objectChild(object.get(objectKey), valueKey))
               return intOr(nested, fallback);
            return intOr(object.get(flatKey), fallback);
         }

      } // namespace json
   } // namespace wasm
} // namespace bespoke
