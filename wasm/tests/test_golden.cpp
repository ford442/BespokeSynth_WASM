// Golden renders: saved patches must keep sounding the same across engine refactors.
//
// Each patch in tests/golden (plus the two bundled savestates) is loaded through a ModuleCanvas,
// rendered offline and compared with the WAV recorded next to it. The WAVs keep every second
// frame of a 44.1 kHz 16-bit render (22.05 kHz, so the fixtures stay small).
// Re-record after an intended sound change: BESPOKE_UPDATE_GOLDEN=1 npm run test:unit
#include "test_common.h"
#include "BespokeWasm/InputAudioBus.h"
#include "BespokeWasm/WasmJson.h"
#include "RecordingRenderer.h"
#include <fstream>
#include <sstream>

namespace
{
   constexpr int kGoldenRate = 44100;
   constexpr double kGoldenSeconds = 0.75;
   constexpr int kGoldenDecimation = 2;
   /** Largest per-sample difference (16-bit LSBs) still counted as the same render. */
   constexpr int kGoldenToleranceLsb = 2;

   struct GoldenPatch
   {
      const char* name;
      const char* path;
      /** Notes and expression played into it (loadPerformance), or null for a patch that plays itself. */
      const char* performance = nullptr;
   };

   constexpr GoldenPatch kGoldenPatches[] = {
      { "starter", "/resource/userdata_original/savestate/wasm-starter.bsk" },
      { "drumkit", "/resource/userdata_original/savestate/wasm-drumkit.bsk" },
      // Re-recorded once (#125): the pre-#125 engine created runtime state lazily in processBlock, which
      // relocated this patch's reverb after block 0 and dropped that block from its tail. Nothing else moved.
      { "wave2-fx", "/golden/wave2-fx.json" },
      { "wave3-notes", "/golden/wave3-notes.json" },
      // Re-recorded once (#127): `gain` now applies its Mod input, which this patch cables from the LFO.
      // Re-recorded again: the ADSR release no longer compounds (it collapsed to silence in a few ms).
      { "every-dsp", "/golden/every-dsp.json" },
      // Three fingers on an MPE controller (#159): a swell, a glide into vibrato, a slide up the key.
      { "mpe-gesture", "/golden/mpe-gesture.json", "/golden/mpe-gesture.notes" },
      // Two note clips (#174): a swung, transposed loop inside a clip, and the whole clip played once.
      { "note-clip", "/golden/note-clip.json" },
   };

   bool readText(const char* path, std::string& out)
   {
      std::ifstream in(path, std::ios::binary);
      if (!in)
         return false;
      std::stringstream buffer;
      buffer << in.rdbuf();
      out = buffer.str();
      return true;
   }

   // clang-format off
   bool updateRequested()
   {
      return EM_ASM_INT({
         return typeof process !== 'undefined' && process.env && process.env['BESPOKE_UPDATE_GOLDEN'] === '1' ? 1 : 0;
      }) != 0;
   }

   /** Writes to wasm/tests/golden on the host (npm runs the suite from the repo root). */
   void writeHostFile(const std::string& name, const std::vector<uint8_t>& bytes)
   {
      const std::string path = "wasm/tests/golden/" + name;
      EM_ASM({ require('fs').writeFileSync(UTF8ToString($0), HEAPU8.subarray($1, $1 + $2)); },
             path.c_str(), bytes.data(), static_cast<int>(bytes.size()));
   }
   // clang-format on

   void putU32(std::vector<uint8_t>& out, uint32_t value)
   {
      for (int i = 0; i < 4; ++i)
         out.push_back(static_cast<uint8_t>(value >> (8 * i)));
   }

   void putU16(std::vector<uint8_t>& out, uint16_t value)
   {
      out.push_back(static_cast<uint8_t>(value));
      out.push_back(static_cast<uint8_t>(value >> 8));
   }

   std::vector<int16_t> toPcm16(const std::vector<float>& interleaved)
   {
      std::vector<int16_t> pcm;
      const size_t frames = interleaved.size() / 2;
      for (size_t frame = 0; frame < frames; frame += kGoldenDecimation)
      {
         for (size_t ch = 0; ch < 2; ++ch)
         {
            const float s = std::max(-1.0f, std::min(1.0f, interleaved[frame * 2 + ch]));
            pcm.push_back(static_cast<int16_t>(std::lround(s * 32767.0f)));
         }
      }
      return pcm;
   }

   std::vector<uint8_t> encodeWav(const std::vector<int16_t>& pcm)
   {
      std::vector<uint8_t> out;
      const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * 2);
      out.insert(out.end(), { 'R', 'I', 'F', 'F' });
      putU32(out, 36 + dataBytes);
      out.insert(out.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
      putU32(out, 16);
      putU16(out, 1); // PCM
      putU16(out, 2);
      putU32(out, kGoldenRate / kGoldenDecimation);
      putU32(out, kGoldenRate / kGoldenDecimation * 4);
      putU16(out, 4);
      putU16(out, 16);
      out.insert(out.end(), { 'd', 'a', 't', 'a' });
      putU32(out, dataBytes);
      for (int16_t s : pcm)
         putU16(out, static_cast<uint16_t>(s));
      return out;
   }

   /** The data chunk of a WAV this file wrote (44-byte header), as samples. */
   bool decodeWav(const std::string& bytes, std::vector<int16_t>& pcm)
   {
      if (bytes.size() < 44 || bytes.compare(0, 4, "RIFF") != 0 || bytes.compare(36, 4, "data") != 0)
         return false;
      pcm.resize((bytes.size() - 44) / 2);
      std::memcpy(pcm.data(), bytes.data() + 44, pcm.size() * 2);
      return true;
   }

   bool renderPatch(const std::string& json, std::vector<float>& interleaved, std::string& error,
                    double seconds = kGoldenSeconds, const char* performancePath = nullptr)
   {
      ModuleCanvas::StateSnapshot loaded;
      int viewMode = 0;
      if (!deserializePatchState(json, loaded, viewMode, error))
         return false;
      ModuleCanvas canvas;
      if (!canvas.applyStateSnapshot(loaded))
      {
         error = "patch did not apply";
         return false;
      }
      canvas.setTransportPlaying(true);
      if (canvas.placeholderCount() > 0)
      {
         error = "patch names a module type this build lacks";
         return false;
      }
      std::vector<AudioGraphEngine::NoteMessage> performance;
      if (performancePath && !loadPerformance(performancePath, performance))
      {
         error = std::string("no performance in ") + performancePath;
         return false;
      }
      return renderGraphOfflinePcm(canvas.createAudioGraphSnapshot(), seconds, kGoldenRate, interleaved, error, performance);
   }
}

void test_golden_renders()
{
   printf("\n=== Golden Patch Renders ===\n");
   SampleStore::instance().setDeviceSampleRate(kGoldenRate);
   // Mic frames left over from the Input tests would leak into the wave-3 patch.
   std::vector<float> drain(4096);
   for (int i = 0; i < 64; ++i)
      InputAudioBus::instance().consume(drain.data(), static_cast<int>(drain.size()));

   const bool update = updateRequested();
   for (const GoldenPatch& patch : kGoldenPatches)
   {
      const std::string label = std::string("Golden '") + patch.name + "'";
      std::string json;
      std::string error;
      std::vector<float> rendered;
      if (!readText(patch.path, json) || !renderPatch(json, rendered, error, kGoldenSeconds, patch.performance))
      {
         printf("  %s: %s\n", patch.path, error.c_str());
         TEST((label + " renders").c_str(), false);
         continue;
      }
      const std::vector<int16_t> pcm = toPcm16(rendered);
      const std::string wavName = std::string(patch.name) + ".wav";
      if (update)
      {
         writeHostFile(wavName, encodeWav(pcm));
         printf("  recorded wasm/tests/golden/%s\n", wavName.c_str());
         continue;
      }

      std::string goldenBytes;
      std::vector<int16_t> golden;
      const bool haveGolden = readText(("/golden/" + wavName).c_str(), goldenBytes) && decodeWav(goldenBytes, golden);
      TEST((label + " has a recorded WAV").c_str(), haveGolden);
      if (!haveGolden)
         continue;
      int worst = 0;
      size_t differing = 0;
      size_t firstBad = pcm.size();
      for (size_t i = 0; i < std::min(golden.size(), pcm.size()); ++i)
      {
         const int diff = std::abs(static_cast<int>(golden[i]) - static_cast<int>(pcm[i]));
         worst = std::max(worst, diff);
         differing += diff > 0 ? 1 : 0;
         if (diff > kGoldenToleranceLsb && firstBad == pcm.size())
            firstBad = i;
      }
      if (worst > kGoldenToleranceLsb || golden.size() != pcm.size())
         printf("  %s: %zu of %zu samples differ, worst by %d LSB, first past tolerance at sample %zu\n", patch.name,
                differing, pcm.size(), worst, firstBad);
      TEST((label + " is not silent").c_str(), *std::max_element(pcm.begin(), pcm.end()) > 300);
      TEST((label + " sounds identical to the recording").c_str(),
           golden.size() == pcm.size() && worst <= kGoldenToleranceLsb);
   }
}

// --- Demo gallery (#127): every demo in resource-pack/demos is a golden render ---
//
// Demos render longer than the patches above (slow attacks, delay tails), so instead of a
// WAV each keeps a hash of its 16-bit render and its loudness in tests/golden/demos.json.
// The hash catches any change; the loudness tolerance says how far off a changed render is.
namespace
{
   constexpr double kDemoSeconds = 3.0;
   constexpr double kDemoLoudnessToleranceDb = 0.5;

   uint64_t fnv1a(const std::vector<int16_t>& pcm)
   {
      uint64_t hash = 1469598103934665603ull;
      for (int16_t sample : pcm)
      {
         for (int shift = 0; shift < 16; shift += 8)
         {
            hash ^= static_cast<uint8_t>(static_cast<uint16_t>(sample) >> shift);
            hash *= 1099511628211ull;
         }
      }
      return hash;
   }

   double rmsDb(const std::vector<int16_t>& pcm)
   {
      double sum = 0.0;
      for (int16_t sample : pcm)
         sum += (sample / 32767.0) * (sample / 32767.0);
      const double rms = pcm.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(pcm.size()));
      return 20.0 * std::log10(std::max(rms, 1e-9));
   }

   double stereoCorrelation(const std::vector<int16_t>& pcm)
   {
      double lr = 0.0, ll = 0.0, rr = 0.0;
      for (size_t i = 0; i + 1 < pcm.size(); i += 2)
      {
         lr += static_cast<double>(pcm[i]) * pcm[i + 1];
         ll += static_cast<double>(pcm[i]) * pcm[i];
         rr += static_cast<double>(pcm[i + 1]) * pcm[i + 1];
      }
      return ll > 0.0 && rr > 0.0 ? lr / std::sqrt(ll * rr) : 1.0;
   }

   std::string hex64(uint64_t value)
   {
      char text[17];
      snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
      return text;
   }
}

void test_golden_demos()
{
   printf("\n=== Demo Gallery Golden Renders ===\n");
   using namespace bespoke::wasm::json;
   SampleStore::instance().setDeviceSampleRate(kGoldenRate);
   std::string indexText;
   JsonValue index;
   std::string error;
   TEST("Demo index is in the resource pack", readText("/resource/demos/index.json", indexText));
   JsonParser indexParser(indexText);
   const bool indexParsed = indexParser.parse(index, error) && index.get("demos") &&
                            index.get("demos")->type == JsonValue::Type::Array;
   TEST("Demo index parses", indexParsed);
   if (!indexParsed)
      return;
   const auto& demos = index.get("demos")->arrayValue;
   TEST("Gallery has at least 8 demos", demos.size() >= 8);

   std::string goldenText;
   JsonValue golden;
   const bool update = updateRequested();
   if (!update && readText("/golden/demos.json", goldenText))
   {
      JsonParser goldenParser(goldenText);
      goldenParser.parse(golden, error);
   }

   std::string recorded = "{\n";
   for (size_t i = 0; i < demos.size(); ++i)
   {
      const std::string id = stringOr(demos[i].get("id"), "");
      const std::string label = "Demo '" + id + "'";
      std::string json;
      std::vector<float> rendered;
      if (!readText(("/resource/demos/" + stringOr(demos[i].get("file"), "")).c_str(), json) ||
          !renderPatch(json, rendered, error, kDemoSeconds))
      {
         printf("  %s: %s\n", id.c_str(), error.c_str());
         TEST((label + " loads every module and renders").c_str(), false);
         continue;
      }
      const std::vector<int16_t> pcm = toPcm16(rendered);
      const std::string hash = hex64(fnv1a(pcm));
      const double loudness = rmsDb(pcm);
      const double correlation = stereoCorrelation(pcm);
      printf("  %-16s %s  %6.2f dBFS  L/R corr %.2f\n", id.c_str(), hash.c_str(), loudness, correlation);
      char line[160];
      snprintf(line, sizeof(line), "  \"%s\": { \"hash\": \"%s\", \"rmsDb\": %.2f }%s\n", id.c_str(), hash.c_str(),
               loudness, i + 1 < demos.size() ? "," : "");
      recorded += line;
      if (update)
         continue;

      TEST((label + " is audible and not clipping flat").c_str(), loudness > -40.0 && loudness < -3.0);
      const JsonValue* expected = golden.get(id);
      TEST((label + " has a golden record").c_str(), expected != nullptr);
      if (!expected)
         continue;
      const double expectedDb = numberOr(expected->get("rmsDb"), -200.0);
      TEST((label + " loudness within 0.5 dB of the recording").c_str(),
           std::fabs(loudness - expectedDb) <= kDemoLoudnessToleranceDb);
      TEST((label + " renders identically to the recording").c_str(), stringOr(expected->get("hash"), "") == hash);
   }
   recorded += "}\n";
   {
      // The chord is lifted 1 s in, and the three seconds of its release are heard to the end.
      std::string json;
      std::vector<float> rendered;
      const bool ok = readText("/resource/demos/unison-pad.json", json) && renderPatch(json, rendered, error, 4);
      const auto levelAt = [&](double seconds)
      {
         const size_t from = static_cast<size_t>(seconds * kGoldenRate) * 2;
         const size_t count = static_cast<size_t>(0.25 * kGoldenRate) * 2;
         double sum = 0.0;
         for (size_t i = from; i < from + count && i < rendered.size(); ++i)
            sum += static_cast<double>(rendered[i]) * rendered[i];
         return 10.0 * std::log10(sum / static_cast<double>(count) + 1e-12);
      };
      printf("  unison-pad: %.1f dB held, %.1f / %.1f / %.1f dB at 1, 2 and 2.7 s into the release\n", levelAt(0.7), levelAt(2.0),
             levelAt(3.0), levelAt(3.7));
      TEST("Demo 'unison-pad' has a long audible release",
           ok && levelAt(0.7) > -30.0 && levelAt(2.0) > levelAt(0.7) - 8.0 && levelAt(3.0) > levelAt(0.7) - 16.0 &&
           levelAt(3.7) < levelAt(3.0) - 3.0);
   }
   if (update)
   {
      writeHostFile("demos.json", std::vector<uint8_t>(recorded.begin(), recorded.end()));
      printf("  recorded wasm/tests/golden/demos.json\n");
   }
}

// --- Demo layouts (#185): no demo opens with modules on top of each other ---
//
// scripts/gen_demos.py lays the demos out from the panel sizes in tests/golden/panels.json.
// After a panel changes size: BESPOKE_UPDATE_GOLDEN=1 npm run test:unit, scripts/gen_demos.py.
void test_demo_layouts()
{
   printf("\n=== Demo Layouts ===\n");
   using namespace bespoke::wasm::json;
   constexpr int kPhoneWidth = 390;
   constexpr int kPhoneHeight = 700;
   std::string indexText, recordedText, error;
   JsonValue index, recorded;
   JsonParser indexParser(indexText);
   const bool indexed = readText("/resource/demos/index.json", indexText) && indexParser.parse(index, error) &&
                        index.get("demos") && index.get("demos")->type == JsonValue::Type::Array;
   TEST("Demo index parses for the layout check", indexed);
   if (!indexed)
      return;
   const bool update = updateRequested();
   JsonParser recordedParser(recordedText);
   if (!update && readText("/golden/panels.json", recordedText))
      recordedParser.parse(recorded, error);

   const auto& demos = index.get("demos")->arrayValue;
   std::string sizes = "{\n";
   for (size_t i = 0; i < demos.size(); ++i)
   {
      const std::string id = stringOr(demos[i].get("id"), "");
      const std::string label = "Demo '" + id + "'";
      std::string json;
      ModuleCanvas::StateSnapshot loaded;
      int viewMode = 0;
      ModuleCanvas canvas;
      if (!readText(("/resource/demos/" + stringOr(demos[i].get("file"), "")).c_str(), json) ||
          !deserializePatchState(json, loaded, viewMode, error) || !canvas.applyStateSnapshot(loaded))
      {
         TEST((label + " loads").c_str(), false);
         continue;
      }

      std::string overlap;
      const std::vector<int> order = canvas.zOrder();
      for (size_t a = 0; a < order.size(); ++a)
      {
         const Module& first = *canvas.getModule(order[a]);
         for (size_t b = a + 1; b < order.size(); ++b)
         {
            const Module& second = *canvas.getModule(order[b]);
            if (first.getX() < second.getX() + second.getWidth() && second.getX() < first.getX() + first.getWidth() &&
                first.getY() < second.getY() + second.visualHeight() &&
                second.getY() < first.getY() + first.visualHeight())
               overlap = ": " + first.getType() + " on " + second.getType();
         }
      }
      TEST((label + " has no overlapping modules" + overlap).c_str(), overlap.empty());

      // The persistent modules keep ids of their own; the rest are created in the patch's order.
      std::vector<const Module*> created;
      for (int moduleId : order)
      {
         if (moduleId != canvas.getTransport()->getId() && moduleId != canvas.getScale()->getId())
            created.push_back(canvas.getModule(moduleId));
      }
      std::string line = "  \"" + id + "\": {";
      const JsonValue* expected = recorded.get(id);
      std::string changed;
      size_t next = 0;
      for (const auto& state : loaded.modules)
      {
         const Module* module = nullptr;
         if (state.type == "transport")
            module = canvas.getTransport();
         else if (state.type == "scale")
            module = canvas.getScale();
         else if (next < created.size())
            module = created[next++];
         if (!module || module->getType() != state.type)
         {
            changed = " (" + state.type + " not found)";
            continue;
         }
         const int width = static_cast<int>(std::ceil(module->getWidth()));
         const int height = static_cast<int>(std::ceil(module->visualHeight()));
         line += (line.back() == '{' ? " \"" : ", \"") + std::to_string(state.id) + "\": [" + std::to_string(width) +
                 ", " + std::to_string(height) + "]";
         const JsonValue* size = expected ? expected->get(std::to_string(state.id)) : nullptr;
         if (!size || size->arrayValue.size() != 2 || numberOr(&size->arrayValue[0], 0.0) != width ||
             numberOr(&size->arrayValue[1], 0.0) != height)
            changed = " (" + state.type + ")";
      }
      sizes += line + " }" + (i + 1 < demos.size() ? "," : "") + "\n";
      if (!update)
         TEST((label + " panel sizes match golden/panels.json" + changed).c_str(), changed.empty());

      // Fitted on a phone, every module is on screen.
      RecordingRenderer phone;
      canvas.render(phone, kPhoneWidth, kPhoneHeight);
      canvas.zoomToFit();
      const ModuleCanvas::StateSnapshot view = canvas.createStateSnapshot();
      std::string outside;
      for (int moduleId : order)
      {
         const Module& module = *canvas.getModule(moduleId);
         const float left = (module.getX() + view.offsetX) * view.scale;
         const float top = (module.getY() + view.offsetY) * view.scale + 40.0f; // the canvas title bar
         if (left < 0.0f || top < 40.0f || left + module.getWidth() * view.scale > kPhoneWidth ||
             top + module.visualHeight() * view.scale > kPhoneHeight)
            outside = ": " + module.getType() + " is off screen";
      }
      TEST((label + " fits a 390 px phone" + outside).c_str(), outside.empty());
   }
   sizes += "}\n";
   if (update)
   {
      writeHostFile("panels.json", std::vector<uint8_t>(sizes.begin(), sizes.end()));
      printf("  recorded wasm/tests/golden/panels.json\n");
   }
}

// --- Catalog wave 5 (#168): one golden per module ---
//
// Each module renders in a short chain built here; tests/golden/wave5.json keeps a hash of the
// 16-bit render and its loudness, as for the demos.
namespace
{
   struct Wave5Step
   {
      const char* type;
      const char* controls = ""; // the body of the module's "controls" object
   };

   struct Wave5Golden
   {
      const char* id; // the module under test
      std::vector<Wave5Step> chain; // cabled output 0 -> input 0, then into the output
      int swept = -1; // a chain step whose first control an LFO sweeps
   };

   std::vector<Wave5Golden> wave5Goldens()
   {
      const Wave5Step beat{ "euclideansequencer" };
      const Wave5Step fm{ "fmsynth" };
      const Wave5Step pluck{ "karplusstrong" };
      // Kick, snare, closed hat and clap, by pad number.
      const Wave5Step drumBeat{ "euclideansequencer", R"("note0": 0, "note1": 1, "note2": 2, "note3": 6)" };
      // A chord every beat, for the note effects.
      const Wave5Step chords{ "chorder", R"("chord": 0)" };
      return {
         { "euclideansequencer", { beat, fm } },
         { "circlesequencer", { { "circlesequencer", R"("ring0a": 4369, "ring1a": 1028, "ring2a": 585)" }, fm } },
         { "polyrhythms", { { "polyrhythms", R"("row0a": 15, "row1a": 5, "row2a": 1)" }, fm } },
         { "notelooper", { beat, { "notelooper", R"("bars": 1, "write": 1)" }, fm } },
         { "m185sequencer", { { "m185sequencer" }, fm } },
         { "slidersequencer", { { "slidersequencer" }, fm } },
         { "playsequencer", { drumBeat, { "playsequencer", R"("write": 1, "measures": 1)" }, { "drumsynth" } } },
         { "notehumanizer", { beat, { "notehumanizer", R"("time": 80, "velocity": 0.5)" }, fm } },
         { "notedelayer", { beat, { "notedelayer", R"("delay": 0.15)" }, fm } },
         { "notelatch", { beat, { "notelatch" }, fm } },
         { "notestrummer", { beat, chords, { "notestrummer", R"("strum": 0.5)" }, pluck }, 2 },
         { "velocityscaler", { beat, { "velocityscaler", R"("scale": 0.5)" }, fm } },
         { "unstablepitch", { beat, { "unstablepitch", R"("amount": 0.5, "warble": 0.6, "noise": 0.2)" }, fm } },
         { "multitapdelay", { beat, pluck, { "multitapdelay", R"("feedback2": 0.4, "pan2": 0.5)" } } },
         { "multibandcompressor", { beat, pluck, { "multibandcompressor" } } },
         { "drumsynth", { drumBeat, { "drumsynth" } } },
         { "singleoscillator", { beat, { "singleoscillator", R"("unison": 3, "detune": 0.01, "fmax": 3000, "fdecay": 200, "fsustain": 0.2)" } } },
         { "audiometer", { beat, fm, { "audiometer" } } },
         { "waveformviewer", { beat, fm, { "waveformviewer" } } },
         { "spectraldisplay", { beat, fm, { "spectraldisplay" } } },
         { "lissajous", { beat, fm, { "lissajous" } } },
         { "keyboarddisplay", { beat, { "keyboarddisplay" }, fm } },
         { "chorddisplayer", { beat, chords, { "chorddisplayer" }, pluck } },
      };
   }

   std::string wave5Patch(const Wave5Golden& golden)
   {
      std::string modules = R"({ "id": 1, "type": "transport", "position": { "x": 0, "y": 0 }, "controls": { "bpm": 120 } },)"
                            R"({ "id": 2, "type": "output", "position": { "x": 0, "y": 0 }, "controls": {} })";
      std::string connections;
      for (size_t i = 0; i < golden.chain.size(); ++i)
      {
         const int id = static_cast<int>(i) + 3;
         modules += R"(,{ "id": )" + std::to_string(id) + R"(, "type": ")" + golden.chain[i].type +
                    R"(", "position": { "x": 0, "y": 0 }, "controls": {)" + golden.chain[i].controls + "} }";
         const int to = i + 1 < golden.chain.size() ? id + 1 : 2;
         connections += std::string(i ? "," : "") + R"({ "source": { "module": )" + std::to_string(id) +
                        R"(, "port": 0 }, "destination": { "module": )" + std::to_string(to) + R"(, "port": 0 } })";
      }
      if (golden.swept >= 0)
      {
         modules += R"(,{ "id": 20, "type": "lfo", "position": { "x": 0, "y": 0 }, "controls": {} })";
         connections += R"(,{ "source": { "module": 20, "port": 0 }, "destination": { "module": )" +
                        std::to_string(golden.swept + 3) + R"(, "port": 65536 }, "depth": 0.5, "bipolar": true })";
      }
      return R"({ "filetype": "bespokesynth", "format": "bespokesynth-wasm-state", "version": 5,)"
             R"( "transport": { "bpm": 120, "playing": true }, "modules": [)" +
             modules + R"(], "connections": [)" + connections + "] }";
   }
}

void test_golden_wave5()
{
   printf("\n=== Catalog Wave 5 Golden Renders ===\n");
   using namespace bespoke::wasm::json;
   SampleStore::instance().setDeviceSampleRate(kGoldenRate);

   std::string goldenText;
   std::string error;
   JsonValue golden;
   const bool update = updateRequested();
   if (!update && readText("/golden/wave5.json", goldenText))
   {
      JsonParser parser(goldenText);
      parser.parse(golden, error);
   }

   const std::vector<Wave5Golden> cases = wave5Goldens();
   std::string recorded = "{\n";
   for (size_t i = 0; i < cases.size(); ++i)
   {
      const std::string id = cases[i].id;
      const std::string label = "Wave 5 '" + id + "'";
      std::vector<float> rendered;
      // Long enough for a one-bar loop to come round.
      if (!renderPatch(wave5Patch(cases[i]), rendered, error, kDemoSeconds))
      {
         printf("  %s: %s\n", id.c_str(), error.c_str());
         TEST((label + " renders").c_str(), false);
         continue;
      }
      const std::vector<int16_t> pcm = toPcm16(rendered);
      const std::string hash = hex64(fnv1a(pcm));
      const double loudness = rmsDb(pcm);
      printf("  %-20s %s  %6.2f dBFS\n", id.c_str(), hash.c_str(), loudness);
      char line[160];
      snprintf(line, sizeof(line), "  \"%s\": { \"hash\": \"%s\", \"rmsDb\": %.2f }%s\n", id.c_str(), hash.c_str(),
               loudness, i + 1 < cases.size() ? "," : "");
      recorded += line;
      TEST((label + " is audible").c_str(), loudness > -55.0);
      if (update)
         continue;

      const JsonValue* expected = golden.get(id);
      TEST((label + " has a golden record").c_str(), expected != nullptr);
      if (!expected)
         continue;
      TEST((label + " loudness within 0.5 dB of the recording").c_str(),
           std::fabs(loudness - numberOr(expected->get("rmsDb"), -200.0)) <= kDemoLoudnessToleranceDb);
      TEST((label + " renders identically to the recording").c_str(), stringOr(expected->get("hash"), "") == hash);
   }
   recorded += "}\n";
   if (update)
   {
      writeHostFile("wave5.json", std::vector<uint8_t>(recorded.begin(), recorded.end()));
      printf("  recorded wasm/tests/golden/wave5.json\n");
   }
}
