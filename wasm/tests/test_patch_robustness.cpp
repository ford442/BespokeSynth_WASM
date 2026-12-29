#include "test_common.h"
#include "BespokeWasm/DesktopSavestate.h"
#include "BespokeWasm/WasmJson.h"
#include "RecordingRenderer.h"
#include <cfloat>
#include <climits>
#include <random>
#include <string>

// --- Patch loading robustness: JSON reader limits, writer validity, control clamping, undo of strings ---

using namespace bespoke::wasm::json;

namespace
{
   bool parses(const std::string& text, JsonValue* out = nullptr, std::string* errorOut = nullptr)
   {
      JsonValue value;
      std::string error;
      JsonParser parser(text);
      const bool ok = parser.parse(value, error);
      if (out)
         *out = std::move(value);
      if (errorOut)
         *errorOut = error;
      return ok;
   }

   double numberOf(const std::string& text)
   {
      JsonValue value;
      return parses(text, &value) && value.type == JsonValue::Type::Number ? value.numberValue : -12345.0;
   }

   std::string stringOf(const std::string& text)
   {
      JsonValue value;
      return parses(text, &value) && value.type == JsonValue::Type::String ? value.stringValue : "<<error>>";
   }

   std::string lower(std::string text)
   {
      for (char& c : text)
         c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      return text;
   }

   float controlOf(ModuleCanvas& canvas, const std::string& type, const std::string& control)
   {
      float value = -9999.0f;
      canvas.getModuleControlValue(canvas.findFirstModuleOfType(type), control, value);
      return value;
   }
}

void test_json_reader_robustness()
{
   printf("\n=== JSON reader robustness ===\n");

   // These two used to throw out of std::stod; only TuningTable.cpp has exception support, so the
   // throw surfaced as an uncaught WebAssembly.Exception out of the load call.
   std::string error;
   TEST("A bare minus is an error, not a throw", !parses("{\"x\": -}", nullptr, &error) && !error.empty());
   TEST("A number that overflows a double is an error", !parses("{\"x\": 1e999}", nullptr, &error) && !error.empty());
   TEST("A negative overflow is an error", !parses("[-1e999]"));
   TEST("A bare minus at the end of the text is an error", !parses("-"));
   TEST("Leading zeros are rejected", !parses("01") && !parses("[00]"));
   TEST("A trailing or leading decimal point is rejected", !parses("1.") && !parses(".5") && !parses("-.5"));
   TEST("An empty exponent is rejected", !parses("1e") && !parses("1e+") && !parses("2E-"));
   TEST("A plus sign is rejected", !parses("+1"));
   TEST("Infinity and NaN tokens are rejected", !parses("inf") && !parses("-Infinity") && !parses("NaN"));

   TEST("Ordinary numbers still parse", numberOf("0") == 0.0 && numberOf("-0") == 0.0 && numberOf("12") == 12.0);
   TEST("Fractions and exponents parse", std::fabs(numberOf("-12.5e-2") + 0.125) < 1e-12 && numberOf("1E+3") == 1000.0 &&
                                         numberOf("0.5") == 0.5);
   TEST("A number that underflows to zero is finite, so it parses", numberOf("1e-999") == 0.0);
   TEST("The largest finite double parses", numberOf("1.7976931348623157e308") == DBL_MAX);

   TEST("Saturating casts: an int cast of 1e30 is clamped", saturateToInt(1e30) == INT_MAX && saturateToInt(-1e30) == INT_MIN);
   TEST("Saturating casts: a float cast of 1e300 is clamped", saturateToFloat(1e300) == FLT_MAX && saturateToFloat(-1e300) == -FLT_MAX);
   TEST("Saturating casts: NaN is zero", saturateToInt(std::nan("")) == 0 && saturateToFloat(std::nan("")) == 0.0f);
   JsonValue big;
   parses("{\"n\": 1e300}", &big);
   TEST("intOr / floatOr saturate a huge loaded number", intOr(big.get("n"), 7) == INT_MAX && floatOr(big.get("n"), 7) == FLT_MAX);
   TEST("intOr / floatOr fall back for a non-number", intOr(nullptr, 7) == 7 && floatOr(nullptr, 7) == 7.0f);

   // Depth.
   TEST("Nesting at the limit parses", parses(std::string(60, '[') + std::string(60, ']')));
   TEST("Nesting past the limit is an error", !parses(std::string(100, '[') + std::string(100, ']'), nullptr, &error) &&
                                              error.find("deeply") != std::string::npos);
   TEST("Unclosed 200000-deep nesting fails without exhausting the stack", !parses(std::string(200000, '[')));
   {
      std::string objects;
      for (int i = 0; i < 100000; ++i)
         objects += "{\"a\":";
      TEST("Unclosed deep objects fail without exhausting the stack", !parses(objects));
   }
   {
      JsonValue out;
      const std::string nested = "[[1]]";
      JsonParser shallow(nested, 1);
      TEST("The depth limit is a parameter", !shallow.parse(out, error));
   }

   // Node budget.
   {
      std::string many = "[";
      for (int i = 0; i < 200; ++i)
         many += i ? ",0" : "0";
      many += "]";
      JsonValue out;
      JsonParser small(many, kMaxJsonDepth, 100);
      TEST("A document over the node budget is an error", !small.parse(out, error) && error.find("large") != std::string::npos);
      JsonValue fresh;
      JsonParser roomy(many, kMaxJsonDepth, 1000);
      TEST("The same document fits a larger budget", roomy.parse(fresh, error) && fresh.arrayValue.size() == 200);
   }

   // Strings.
   TEST("\\u escapes decode to UTF-8", stringOf("\"\\u00e9\"") == "\xC3\xA9" && stringOf("\"\\u20AC\"") == "\xE2\x82\xAC" &&
                                       stringOf("\"\\u0041\"") == "A");
   TEST("A surrogate pair decodes to one code point", stringOf("\"\\ud83d\\ude00\"") == "\xF0\x9F\x98\x80");
   TEST("A lone surrogate becomes U+FFFD", stringOf("\"\\ud83dx\"") == "\xEF\xBF\xBDx" && stringOf("\"\\ude00\"") == "\xEF\xBF\xBD");
   TEST("A bad \\u escape is an error", !parses("\"\\u12g4\"") && !parses("\"\\u12\"") && !parses("\"\\u\""));
   TEST("An unknown escape is an error", !parses("\"\\q\""));
   TEST("Standard escapes decode", stringOf("\"a\\n\\t\\\"\\\\\\/b\"") == "a\n\t\"\\/b");
   TEST("A raw control character in a string is still read (older saves)", stringOf("\"a\x01"
                                                                                    "b\"") ==
                                                                           "a\x01"
                                                                           "b");
   TEST("A UTF-8 byte order mark is skipped", parses("\xEF\xBB\xBF{\"a\":1}"));
   TEST("Trailing data is an error", !parses("{} x") && !parses("1 2"));
   TEST("An unterminated string is an error", !parses("\"abc") && !parses("\"abc\\"));
   {
      JsonValue out;
      parses("{\"a\":1,\"a\":2}", &out);
      TEST("The last duplicate key wins", numberOf("{\"a\":1}") == -12345.0 && intOr(out.get("a"), 0) == 2);
   }

   // A large flat document parses and keeps every value (children are moved, not copied per level).
   {
      std::string text = "{\"list\":[";
      for (int i = 0; i < 20000; ++i)
         text += (i ? ",{\"v\":" : "{\"v\":") + std::to_string(i) + "}";
      text += "]}";
      JsonValue out;
      TEST("A 20000-element document parses", parses(text, &out) && out.get("list") && out.get("list")->arrayValue.size() == 20000);
      TEST("Its last element is intact", intOr(out.get("list")->arrayValue.back().get("v"), -1) == 19999);
   }
}

void test_patch_writer_validity()
{
   printf("\n=== Patch writer validity ===\n");

   TEST("escapeJson escapes control characters", escapeJson(std::string("a\x01\x1f\b\f\n\r\t", 8)) == "a\\u0001\\u001f\\b\\f\\n\\r\\t");
   TEST("escapeJson keeps quotes and backslashes valid", escapeJson("q\"b\\") == "q\\\"b\\\\");
   TEST("escapeJson passes UTF-8 through", escapeJson("\xC3\xA9") == "\xC3\xA9");
   {
      std::string out;
      appendNumber(out, std::nan(""));
      out += ",";
      appendNumber(out, HUGE_VAL, 6, 5.0);
      out += ",";
      appendNumber(out, 1.5, 2);
      TEST("appendNumber never writes inf or nan", out == "0.000000,5.000000,1.50");
   }
   {
      std::string out;
      appendNumber(out, 1e300);
      JsonValue value;
      TEST("A huge finite number is still valid JSON", parses(out, &value) && value.numberValue == 1e300);
   }

   ModuleCanvas::StateSnapshot snapshot;
   snapshot.offsetX = -HUGE_VALF;
   snapshot.scale = std::nanf("");
   snapshot.transportBPM = HUGE_VALF;
   ModuleCanvas::StateModule osc;
   osc.id = 5;
   osc.type = "oscillator";
   osc.x = std::nanf("");
   osc.y = 12.0f;
   osc.controls["frequency"] = std::nanf("");
   osc.controls["volume"] = HUGE_VALF;
   osc.controls["waveform"] = 2.0f;
   osc.extras["note"] = std::string("tab\there \x01\b\f\x1f \"quoted\" \\ caf\xC3\xA9");
   snapshot.modules.push_back(osc);
   MidiCcBinding binding;
   binding.cc = 7;
   binding.moduleId = 5;
   binding.controlName = "volume";
   binding.min = std::nanf("");
   binding.max = HUGE_VALF;
   snapshot.midiCcMap.push_back(binding);

   const std::string json = serializePatchState(snapshot, 0);
   const std::string lowered = lower(json);
   TEST("A saved patch never contains inf or nan", lowered.find("inf") == std::string::npos && lowered.find("nan") == std::string::npos);
   bool rawControl = false;
   for (const char c : json)
      rawControl = rawControl || (static_cast<unsigned char>(c) < 0x20 && c != '\n');
   TEST("A saved patch has no raw control characters", !rawControl);
   JsonValue parsed;
   std::string error;
   TEST("A patch with non-finite numbers is still valid JSON", parses(json, &parsed, &error));

   ModuleCanvas::StateSnapshot loaded;
   int viewMode = 0;
   TEST("... and loads", deserializePatchState(json, loaded, viewMode, error));
   TEST("A non-finite control is left out, so the loader supplies the default",
        loaded.modules.size() == 1 && loaded.modules[0].controls.count("frequency") &&
        loaded.modules[0].controls["frequency"] == 440.0f);
   TEST("Other controls survive", loaded.modules[0].controls["waveform"] == 2.0f);
   TEST("A non-finite position saves as 0", loaded.modules[0].x == 0.0f && loaded.modules[0].y == 12.0f);
   TEST("A non-finite scale saves as 1", loaded.scale == 1.0f);
   TEST("A non-finite BPM saves as 120", loaded.transportBPM == 120.0f);
   TEST("Control characters in a string round-trip exactly",
        loaded.modules[0].extras["note"] == osc.extras["note"]);
   TEST("A non-finite MIDI range saves as 0..1",
        loaded.midiCcMap.size() == 1 && loaded.midiCcMap[0].min == 0.0f && loaded.midiCcMap[0].max == 1.0f);
}

void test_patch_load_clamps_controls()
{
   printf("\n=== Loaded controls are clamped to their descriptors ===\n");

   // Negative and enormous values for every choice control that indexes a name table.
   const char* hostile = R"({
      "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,
      "transport": { "bpm": 1e30, "playing": false },
      "modules": [
         { "id": 1, "type": "oscillator", "position": {"x": 10, "y": 80},
           "controls": { "waveform": -1, "volume": 1e300, "frequency": -5 } },
         { "id": 2, "type": "filter", "position": {"x": 300, "y": 80},
           "controls": { "type": -7, "cutoff": 1e38, "resonance": -3 } },
         { "id": 3, "type": "lfo", "position": {"x": 10, "y": 300},
           "controls": { "shape": -2, "rate": 1e30, "depth": 9 } },
         { "id": 4, "type": "scale", "position": {"x": 300, "y": 300},
           "controls": { "root": -3, "type": 1000 } },
         { "id": 5, "type": "stepsequencer", "position": {"x": 10, "y": 500},
           "controls": { "pitch": 1e10, "pattern": -1, "steps": 99999 } },
         { "id": 6, "type": "delay", "position": {"x": 300, "y": 500},
           "controls": { "time": -1, "feedback": 50, "unknown_control": 1e30 } },
         { "id": 7, "type": "no_such_module_type", "position": {"x": 600, "y": 80},
           "controls": { "mystery": -4.5 } }
      ],
      "connections": []
   })";

   ModuleCanvas::StateSnapshot snapshot;
   int viewMode = 0;
   std::string error;
   TEST("A hostile patch deserializes", deserializePatchState(hostile, snapshot, viewMode, error));

   ModuleCanvas canvas;
   TEST("... and applies", canvas.applyStateSnapshot(snapshot));
   TEST("waveform -1 loads as the first waveform", controlOf(canvas, "oscillator", "waveform") == 0.0f);
   TEST("volume 1e300 loads as the maximum", controlOf(canvas, "oscillator", "volume") == 1.0f);
   TEST("A negative frequency loads as the minimum", controlOf(canvas, "oscillator", "frequency") == 20.0f);
   TEST("filter type -7 loads as the first type", controlOf(canvas, "filter", "type") == 0.0f);
   TEST("A huge cutoff loads as the maximum", controlOf(canvas, "filter", "cutoff") == 20000.0f);
   TEST("A negative resonance loads as the minimum", controlOf(canvas, "filter", "resonance") == 0.0f);
   TEST("lfo shape -2 loads as the first shape", controlOf(canvas, "lfo", "shape") == 0.0f);
   TEST("An enormous LFO rate loads as the maximum", controlOf(canvas, "lfo", "rate") == 20.0f);
   TEST("Scale root -3 loads as C", controlOf(canvas, "scale", "root") == 0.0f);
   TEST("Scale type 1000 loads as the last type", controlOf(canvas, "scale", "type") == 6.0f);
   TEST("A sequencer pitch of 1e10 loads as the maximum", controlOf(canvas, "stepsequencer", "pitch") == 127.0f);
   TEST("A negative delay time loads as the minimum", controlOf(canvas, "delay", "time") == 0.01f);
   TEST("A huge transport BPM loads as the maximum", canvas.createStateSnapshot().transportBPM == 400.0f);

   bool placeholderKept = false;
   for (const auto& module : canvas.createStateSnapshot().modules)
      placeholderKept = placeholderKept || module.type == "no_such_module_type";
   TEST("An unknown module type still loads as a placeholder", placeholderKept);

   // Everything that indexes a table has to survive drawing.
   RecordingRenderer renderer;
   canvas.render(renderer, 1280, 720);
   TEST("The canvas draws every clamped module", renderer.calls.size() > 0);

   const std::string saved = serializePatchState(canvas.createStateSnapshot(), 0);
   ModuleCanvas::StateSnapshot reread;
   TEST("The re-saved patch loads", deserializePatchState(saved, reread, viewMode, error));
   float rereadWaveform = -9.0f;
   for (const auto& module : reread.modules)
   {
      if (module.type == "oscillator")
         rereadWaveform = module.controls.at("waveform");
   }
   TEST("The re-saved patch holds the clamped values", rereadWaveform == 0.0f);

   // A view scrolled out of all proportion still draws its dot grid, on the screen (seeds/patch/far-view.json).
   RecordingRenderer far;
   far.drawDotGrid(0.0f, 40.0f, 200.0f, 100.0f, 20.0f, -1.1e30f, 6.8e36f, 1.0f);
   size_t onScreen = 0;
   for (const RecordingRenderer::Call& call : far.calls)
      onScreen += call.op == "circle" && call.x >= 0.0f && call.x <= 200.0f && call.y >= 40.0f && call.y <= 140.0f ? 1 : 0;
   TEST("A far-off view offset leaves the dot grid on the screen", onScreen >= 50 && onScreen == far.count("circle"));

   // The module classes are safe on their own too: the live setters (MIDI, API, scripts, undo) skip the loader.
   canvas.setModuleControlValue(canvas.findFirstModuleOfType("oscillator"), "waveform", -9.0f);
   canvas.setModuleControlValue(canvas.findFirstModuleOfType("filter"), "type", 77.0f);
   canvas.setModuleControlValue(canvas.findFirstModuleOfType("lfo"), "shape", std::nanf(""));
   canvas.setModuleControlValue(canvas.findFirstModuleOfType("scale"), "root", -1.0f);
   RecordingRenderer live;
   canvas.render(live, 1280, 720);
   TEST("A live out-of-range set cannot index a table out of range",
        controlOf(canvas, "oscillator", "waveform") == 0.0f && controlOf(canvas, "filter", "type") == 2.0f &&
        controlOf(canvas, "lfo", "shape") == 0.0f && controlOf(canvas, "scale", "root") == 0.0f);
}

void test_undo_string_properties()
{
   printf("\n=== Undo / redo of string properties ===\n");

   ModuleCanvas canvas;
   canvas.clearUndoHistory();
   const int script = canvas.createModule("script", 100.0f, 100.0f);
   TEST("A script module spawns", script >= 0);
   TEST("Spawning is one undo step", canvas.undoDepth() == 1);

   canvas.setModuleStringProperty(script, "script", "play(60)");
   canvas.setModuleStringProperty(script, "script", "play(72)");
   auto code = [&]()
   {
      std::string text;
      canvas.getModuleStringProperty(script, "script", text);
      return text;
   };
   TEST("Script code edits are undo steps", canvas.undoDepth() == 3 && code() == "play(72)");

   canvas.setModuleStringProperty(script, "status", "running");
   TEST("Runtime-only state (status) is not an undo step", canvas.undoDepth() == 3);
   canvas.setModuleStringProperty(script, "script", "play(72)");
   TEST("Setting the same text again is not an undo step", canvas.undoDepth() == 3);

   TEST("Undo restores the previous code", canvas.undo() && code() == "play(60)");
   TEST("Undo again restores the empty script", canvas.undo() && code().empty());
   TEST("Undo again removes the module", canvas.undo() && canvas.getModule(script) == nullptr);
   TEST("Redo brings the module back", canvas.redo() && canvas.getModule(script) != nullptr);
   TEST("Redo replays the first edit (creation-time state had no code)", canvas.redo() && code() == "play(60)");
   TEST("Redo replays the second edit", canvas.redo() && code() == "play(72)");
   TEST("Nothing is left to redo", !canvas.redo());

   // Delete, then undo: the code comes back with the module.
   canvas.deleteModule(script);
   TEST("Deleting removes the module", canvas.getModule(script) == nullptr);
   TEST("Undoing the delete restores the code", canvas.undo() && canvas.getModule(script) && code() == "play(72)");

   // A sample assignment is a string property too.
   const int sampler = canvas.createModule("sampler", 400.0f, 100.0f);
   canvas.setModuleStringProperty(sampler, "sampleHash", "deadbeef");
   std::string hash;
   canvas.getModuleStringProperty(sampler, "sampleHash", hash);
   TEST("A sample assignment is recorded", hash == "deadbeef");
   canvas.undo();
   canvas.getModuleStringProperty(sampler, "sampleHash", hash);
   TEST("Undo unassigns the sample", hash.empty());
   canvas.redo();
   canvas.getModuleStringProperty(sampler, "sampleHash", hash);
   TEST("Redo reassigns the sample", hash == "deadbeef");

   // An undo step must reach the audio graph: the snapshot names the sample/script by string.
   const auto before = canvas.getAudioGraphSnapshot();
   canvas.undo();
   const auto after = canvas.getAudioGraphSnapshot();
   TEST("Undoing a string edit republishes the audio graph", before && after && after->generation > before->generation);

   // A load clears history, so a step can never refer to a module of the previous patch.
   ModuleCanvas::StateSnapshot empty;
   canvas.applyStateSnapshot(empty);
   TEST("Loading a patch clears the undo history", canvas.undoDepth() == 0 && canvas.redoDepth() == 0);
}

void test_desktop_import_hostile_layouts()
{
   printf("\n=== Desktop import: hostile layouts ===\n");

   ModuleCanvas::StateSnapshot snapshot;
   DesktopImportReport report;
   std::string error;

   const char* hostile = R"({
      "modules": [
         { "name": "osc", "type": "oscillator", "position": [1e300, "x"], "vol": 1e300, "osc": 1e300,
           "target": "gain, ,nobody,gain~gain",
           "target99999999999999999999": "gain", "target2147483648": "gain", "target3": "gain" },
         { "name": "gain", "type": "gain", "position": [null, {}], "target": "gain" },
         { "name": "fm", "type": "fmsynth", "voicelimit": -1e300, "position": "nope" },
         { "name": "grid", "type": "notesequencer", "gridsteps": 1e300, "gridrows": -5, "position": [] },
         { "type": "", "name": "no type" },
         7, null, "text", [1, 2]
      ]
   })";
   TEST("A layout with absurd values imports", importDesktopLayout(hostile, snapshot, report, error));
   TEST("Its modules are all read", report.modules == 4);
   const ModuleCanvas::StateModule* osc = nullptr;
   for (const auto& module : snapshot.modules)
      osc = module.type == "singleoscillator" ? &module : osc;
   TEST("A huge position is clamped, not overflowed to infinity", osc && std::isfinite(osc->x) && std::isfinite(osc->y));
   TEST("A huge volume alias is clamped to the descriptor range", osc && osc->controls.count("vol") && osc->controls.at("vol") == 1.0f);
   TEST("An out-of-range waveform alias is ignored", osc && osc->controls.count("osc") == 0);

   ModuleCanvas canvas;
   TEST("The imported hostile layout applies", canvas.applyStateSnapshot(snapshot));
   RecordingRenderer renderer;
   canvas.render(renderer, 1280, 720);
   TEST("... and draws", renderer.calls.size() > 0);

   TEST("A non-object root is an error, not a crash", !importDesktopLayout("[1,2,3]", snapshot, report, error));
   TEST("A truncated layout is an error", !importDesktopLayout("{\"modules\": [{\"type\": \"gain\"", snapshot, report, error));
   TEST("An overflowing number in a layout is an error", !importDesktopLayout("{\"modules\": [{\"type\":\"gain\",\"vol\": 1e999}]}", snapshot, report, error));
}

void test_patch_load_mutation_sweep()
{
   printf("\n=== Patch load: mutation sweep ===\n");

   // A deterministic cut of what the libFuzzer target does: mutate real patches byte by byte and
   // require that loading, applying and drawing them returns instead of trapping. The fuzz target
   // (wasm/tests/fuzz) runs the same path under ASan/UBSan with coverage guidance.
   ModuleCanvas::StateSnapshot seed;
   ModuleCanvas::StateModule osc;
   osc.id = 1;
   osc.type = "oscillator";
   osc.controls = { { "waveform", 2.0f }, { "volume", 0.5f }, { "frequency", 220.0f } };
   seed.modules.push_back(osc);
   ModuleCanvas::StateModule filter;
   filter.id = 2;
   filter.type = "filter";
   filter.controls = { { "type", 1.0f }, { "cutoff", 900.0f }, { "resonance", 0.3f } };
   seed.modules.push_back(filter);
   ModuleCanvas::StateModule lfo;
   lfo.id = 3;
   lfo.type = "lfo";
   lfo.controls = { { "shape", 3.0f }, { "rate", 2.0f }, { "depth", 0.5f } };
   lfo.extras["label"] = "mod";
   seed.modules.push_back(lfo);
   ModuleCanvas::StateModule scale;
   scale.id = 4;
   scale.type = "scale";
   scale.controls = { { "root", 7.0f }, { "type", 2.0f } };
   seed.modules.push_back(scale);
   ModuleCanvas::StateModule clip;
   clip.id = 5;
   clip.type = "noteclip";
   clip.controls = { { "start", 0.0f }, { "length", 4.0f }, { "launch", 0.0f } };
   clip.extras["clip"] = "{\"length\":4,\"notes\":[[0,1,60,0.8],[0.5,0.25,64,0.7,0.1,0.2,0.3],[2,3,67,1]]}";
   seed.modules.push_back(clip);
   seed.connections.push_back({ 1, 0, 2, 0 });
   const std::string base = serializePatchState(seed, 0);

   std::mt19937 rng(0xB35F);
   const char alphabet[] = "-+0123456789.eE{}[],:\"\\ntfu\x01\xff";
   int loaded = 0;
   int rejected = 0;
   constexpr int kRounds = 400;
   for (int round = 0; round < kRounds; ++round)
   {
      std::string text = base;
      const int edits = 1 + static_cast<int>(rng() % 4);
      for (int e = 0; e < edits; ++e)
      {
         const size_t at = rng() % text.size();
         switch (rng() % 3)
         {
            case 0:
               text[at] = alphabet[rng() % (sizeof(alphabet) - 1)];
               break;
            case 1:
               text.erase(at, 1 + rng() % 8);
               break;
            default:
               text.insert(at, std::string(1 + rng() % 6, alphabet[rng() % (sizeof(alphabet) - 1)]));
               break;
         }
         if (text.empty())
            text = "{";
      }
      ModuleCanvas::StateSnapshot parsedSnapshot;
      int viewMode = 0;
      std::string error;
      if (!deserializePatchState(text, parsedSnapshot, viewMode, error))
      {
         ++rejected;
         continue;
      }
      ++loaded;
      ModuleCanvas canvas;
      canvas.applyStateSnapshot(parsedSnapshot);
      RecordingRenderer renderer;
      canvas.render(renderer, 1280, 720);
      const std::string again = serializePatchState(canvas.createStateSnapshot(), 0);
      ModuleCanvas::StateSnapshot reparsed;
      if (!deserializePatchState(again, reparsed, viewMode, error))
      {
         TEST("A patch the app saved always reloads", false);
         return;
      }
   }
   printf("  (%d mutants loaded, %d rejected)\n", loaded, rejected);
   TEST("Mutated patches either load or fail cleanly", loaded + rejected == kRounds);
   TEST("Some mutants load and some are rejected", loaded > 0 && rejected > 0);
}
