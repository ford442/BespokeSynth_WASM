/**
 * BespokeSynth WASM - What an export renders: a silent input, a tail without new notes, and the
 * same samples from the export Worker's engine as from the in-page bounce.
 */

#include "test_common.h"

#include "BespokeWasm/AudioGraphEngine.h"
#include "BespokeWasm/AudioGraphSnapshotCodec.h"
#include "BespokeWasm/AudioWorkletEngine.h"
#include "BespokeWasm/InputAudioBus.h"
#include "BespokeWasm/ModuleCanvas.h"
#include "BespokeWasm/OfflineRender.h"

#include <cmath>
#include <string>
#include <vector>

using namespace bespoke::wasm;

extern "C" {
int bespoke_audio_init(int sampleRate, int maxBlock);
void bespoke_audio_process(float* left, float* right, int frames, double blockFrame);
int bespoke_audio_load_offline(const unsigned char* bytes, int length);
void bespoke_audio_set_tail_mode(int enabled);
}

namespace
{
   float peakOf(const std::vector<float>& samples, size_t from = 0)
   {
      float peak = 0.0f;
      for (size_t i = from; i < samples.size(); ++i)
         peak = std::max(peak, std::fabs(samples[i]));
      return peak;
   }
}

void test_offline_export()
{
   constexpr int kRate = 48000;
   std::string error;

   {
      // The mic is on and has frames waiting: the export hears silence and leaves them there.
      ModuleCanvas canvas;
      const int input = canvas.createModule("input", 0, 0);
      const int output = canvas.createModule("output", 300, 0);
      canvas.connectModules(input, 0, output, 0);
      InputAudioBus::instance().setCaptureActive(true);
      const std::vector<float> mic(256, 0.5f);
      InputAudioBus::instance().push(mic.data(), static_cast<int>(mic.size()));

      std::vector<float> out;
      TEST("Export renders", renderGraphOfflinePcm(canvas.createAudioGraphSnapshot(), 0.1, kRate, out, error));
      TEST("Export does not hear the live input", peakOf(out) == 0.0f);
      std::vector<float> left(256, 0.0f);
      InputAudioBus::instance().consume(left.data(), static_cast<int>(left.size()));
      TEST("The live input's frames are still there", left.front() == 0.5f && left.back() == 0.5f);
      InputAudioBus::instance().setCaptureActive(false);
   }

   {
      ModuleCanvas canvas;
      const int sequencer = canvas.createModule("notesequencer", 0, 0);
      const int synth = canvas.createModule("fmsynth", 300, 0);
      const int output = canvas.createModule("output", 600, 0);
      canvas.connectModules(sequencer, 0, synth, 0);
      canvas.connectModules(synth, 0, output, 0);

      std::vector<uint8_t> bytes;
      encodeAudioGraphSnapshot(canvas.createAudioGraphSnapshot(), bytes);
      TEST("Export engine initializes", bespoke_audio_init(kRate, 128) == 0);
      TEST("Export engine takes the snapshot",
           bespoke_audio_load_offline(bytes.data(), static_cast<int>(bytes.size())) == 0);

      std::vector<float> reference;
      renderGraphOfflinePcm(canvas.createAudioGraphSnapshot(), 1.0, kRate, reference, error);
      std::vector<float> rendered;
      float left[128];
      float right[128];
      auto render = [&](int blocks)
      {
         for (int b = 0; b < blocks; ++b)
         {
            bespoke_audio_process(left, right, 128, -1.0);
            for (int i = 0; i < 128; ++i)
            {
               rendered.push_back(left[i]);
               rendered.push_back(right[i]);
            }
         }
      };
      render(kRate / 128);
      bool identical = rendered.size() <= reference.size();
      for (size_t i = 0; identical && i < rendered.size(); ++i)
         identical = rendered[i] == reference[i];
      TEST("Export engine renders what the in-page bounce renders", identical && peakOf(rendered) > 0.01f);

      bespoke_audio_set_tail_mode(1);
      rendered.clear();
      render(4 * kRate / 128);
      TEST("No new note starts in the tail, so it rings out to silence",
           peakOf(rendered, rendered.size() / 2) < 1.0e-4f);
      bespoke_audio_set_tail_mode(0);
   }
}
