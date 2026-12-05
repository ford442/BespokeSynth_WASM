// Audio correctness regressions (code review at a2a89e23): each case failed before its fix.
#include "test_common.h"

namespace
{
   int risingZeroCrossings(const std::vector<float>& v)
   {
      int count = 0;
      for (size_t i = 1; i < v.size(); ++i)
         if (v[i - 1] < 0.0f && v[i] >= 0.0f)
            ++count;
      return count;
   }

   /** Runs an ADSR to sustain, releases it, and returns the level `afterSeconds` into the release. */
   float adsrLevelIntoRelease(float sampleRate, float releaseMs, float afterSeconds)
   {
      AdsrModuleAdapter adapter;
      AdsrParams params{};
      adapter.fillParams({ { "attack", 1.0f }, { "decay", 1.0f }, { "sustain", 1.0f }, { "release", releaseMs } }, &params);
      AdsrAdapterRuntimeState runtime{};
      adapter.initRuntimeState(&runtime);

      const int block = 128;
      std::vector<float> buffer(block, 1.0f);
      WasmAudioProcessContext context;
      context.sampleRate = sampleRate;
      context.numSamples = block;

      WasmNoteEvent on{ 60, 1.0f, true };
      context.notes = &on;
      context.noteCount = 1;
      adapter.processMono(&runtime, &params, buffer.data(), context);
      context.notes = nullptr;
      context.noteCount = 0;
      for (int b = 0; b < 20; ++b) // well past attack + decay
      {
         std::fill(buffer.begin(), buffer.end(), 1.0f);
         adapter.processMono(&runtime, &params, buffer.data(), context);
      }

      WasmNoteEvent off{ 60, 0.0f, false };
      context.notes = &off;
      context.noteCount = 1;
      const int releaseBlocks = static_cast<int>(afterSeconds * sampleRate / block);
      for (int b = 0; b < releaseBlocks; ++b)
      {
         std::fill(buffer.begin(), buffer.end(), 1.0f);
         adapter.processMono(&runtime, &params, buffer.data(), context);
         context.notes = nullptr;
         context.noteCount = 0;
      }
      return buffer.back();
   }
}

void test_audio_correctness()
{
   printf("\n=== Audio Correctness Regressions ===\n");

   // ADSR release must be a linear ramp from the level latched at note-off, not compound.
   for (float rate : { 44100.0f, 48000.0f, 96000.0f })
   {
      const float half = adsrLevelIntoRelease(rate, 5000.0f, 2.5f);
      char name[96];
      snprintf(name, sizeof(name), "ADSR 5 s release is half-way at 2.5 s (%.0f Hz, got %.3f)", rate, half);
      TEST(name, std::fabs(half - 0.5f) < 0.05f);
   }
   TEST("ADSR 5 s release still audible after 100 ms", adsrLevelIntoRelease(48000.0f, 5000.0f, 0.1f) > 0.9f);

   // Switching filter type must take effect without a cutoff/Q change.
   {
      const FilterModuleAdapter adapter;
      FilterParams params{};
      adapter.fillParams({ { "cutoff", 1000.0f }, { "resonance", 0.0f }, { "type", 0.0f } }, &params);
      FilterAdapterRuntimeState runtime{};
      adapter.initRuntimeState(&runtime);
      WasmAudioProcessContext context;
      context.sampleRate = 48000.0f;
      context.numSamples = 4800;
      std::vector<float> dc(4800, 1.0f);
      adapter.processMono(&runtime, &params, dc.data(), context);
      TEST("Lowpass passes DC", std::fabs(dc.back() - 1.0f) < 0.05f);

      params.type = 1; // highpass, same cutoff and Q
      std::fill(dc.begin(), dc.end(), 1.0f);
      adapter.processMono(&runtime, &params, dc.data(), context);
      TEST("Filter type switch to highpass blocks DC without moving cutoff", std::fabs(dc.back()) < 0.05f);
   }

   // Sampler Loop mode with loopStart = 1.0 must not read past the buffer.
   {
      const int frames = 64;
      std::vector<float> pcm(frames, 0.5f);
      SampleBuffer sample(std::move(pcm), 1, 48000, "loop-edge", "edge.wav");
      SamplerModuleAdapter adapter;
      SamplerParams params{};
      adapter.fillParams({ { "loopStart", 1.0f }, { "loopEnd", 1.0f }, { "mode", 1.0f }, { "volume", 1.0f } }, &params);
      params.sample = &sample;
      TEST("Sampler loop edge params are in Loop mode", params.mode == static_cast<int>(SamplerPlayMode::Loop));
      std::vector<unsigned char> storage(adapter.runtimeStateSize());
      adapter.initRuntimeState(storage.data());
      std::vector<float> out(512, 0.0f);
      WasmNoteEvent on{ 60, 1.0f, true };
      WasmAudioProcessContext context;
      context.sampleRate = 48000.0f;
      context.numSamples = 512;
      context.notes = &on;
      context.noteCount = 1;
      adapter.processMono(storage.data(), &params, out.data(), context);
      bool inBounds = true;
      for (int i = frames; i < 512; ++i)
         inBounds = inBounds && std::isfinite(out[i]) && std::fabs(out[i] - 0.5f) < 1e-4f;
      TEST("Sampler loopStart=1.0 holds the last frame instead of reading past it", inBounds);
      adapter.destroyRuntimeState(storage.data());
   }

   // The oscillator's Mod input must change pitch (2 octaves per unit).
   {
      OscillatorModuleAdapter adapter;
      OscillatorParams params{};
      adapter.fillParams({ { "frequency", 440.0f }, { "volume", 1.0f }, { "waveform", 0.0f } }, &params);
      auto render = [&](float modValue)
      {
         std::vector<unsigned char> storage(adapter.runtimeStateSize());
         adapter.initRuntimeState(storage.data());
         std::vector<float> mod(48000, modValue);
         std::vector<float> out(48000, 0.0f);
         WasmAudioProcessContext context;
         context.sampleRate = 48000.0f;
         context.numSamples = 48000;
         context.modulationBuffer = mod.data();
         adapter.processMono(storage.data(), &params, out.data(), context);
         adapter.destroyRuntimeState(storage.data());
         return risingZeroCrossings(out);
      };
      const int base = render(0.0f);
      const int up = render(0.5f);
      TEST("Oscillator without mod runs at its frequency", std::abs(base - 440) <= 2);
      TEST("Oscillator Mod +0.5 raises pitch one octave", std::abs(up - 880) <= 3);
   }
}
