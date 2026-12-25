/**
 * BespokeSynth WASM - Drum synth adapter implementation
 */

#include "BespokeWasm/adapters/DrumSynthModuleAdapter.h"
#include "BespokeWasm/dsp/BlepOscillator.h"
#include <algorithm>
#include <cmath>

namespace bespoke
{
   namespace wasm
   {
      namespace
      {
         constexpr const char* kWaves[] = { "sine", "saw", "square", "triangle" };

         constexpr ParamDescriptor kParams[] = {
            { .id = 0, .name = "vol", .minValue = 0.0f, .maxValue = 2.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, vol), .flags = kParamClamp, .label = "Master" },
            { .id = 1, .name = "vol0", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.8f, .offset = offsetof(DrumSynthParams, pad[0].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 2, .name = "noise0", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[0].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 3, .name = "type0", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[0].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 4, .name = "freqmax0", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 150.0f, .offset = offsetof(DrumSynthParams, pad[0].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 5, .name = "freqmin0", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 40.0f, .offset = offsetof(DrumSynthParams, pad[0].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 6, .name = "tonedecay0", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 300.0f, .offset = offsetof(DrumSynthParams, pad[0].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 7, .name = "noisedecay0", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 40.0f, .offset = offsetof(DrumSynthParams, pad[0].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 8, .name = "freqdecay0", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 120.0f, .offset = offsetof(DrumSynthParams, pad[0].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 9, .name = "cutoffmax0", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[0].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 10, .name = "cutoffmin0", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[0].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 11, .name = "q0", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[0].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 12, .name = "filterdecay0", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[0].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 13, .name = "vol1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(DrumSynthParams, pad[1].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 14, .name = "noise1", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.7f, .offset = offsetof(DrumSynthParams, pad[1].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 15, .name = "type1", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 3.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[1].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 16, .name = "freqmax1", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 260.0f, .offset = offsetof(DrumSynthParams, pad[1].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 17, .name = "freqmin1", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 170.0f, .offset = offsetof(DrumSynthParams, pad[1].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 18, .name = "tonedecay1", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 120.0f, .offset = offsetof(DrumSynthParams, pad[1].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 19, .name = "noisedecay1", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 180.0f, .offset = offsetof(DrumSynthParams, pad[1].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 20, .name = "freqdecay1", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 80.0f, .offset = offsetof(DrumSynthParams, pad[1].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 21, .name = "cutoffmax1", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[1].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 22, .name = "cutoffmin1", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[1].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 23, .name = "q1", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[1].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 24, .name = "filterdecay1", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[1].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 25, .name = "vol2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.5f, .offset = offsetof(DrumSynthParams, pad[2].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 26, .name = "noise2", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.65f, .offset = offsetof(DrumSynthParams, pad[2].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 27, .name = "type2", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[2].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 28, .name = "freqmax2", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[2].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 29, .name = "freqmin2", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[2].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 30, .name = "tonedecay2", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[2].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 31, .name = "noisedecay2", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 45.0f, .offset = offsetof(DrumSynthParams, pad[2].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 32, .name = "freqdecay2", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[2].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 33, .name = "cutoffmax2", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[2].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 34, .name = "cutoffmin2", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[2].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 35, .name = "q2", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[2].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 36, .name = "filterdecay2", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[2].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 37, .name = "vol3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.45f, .offset = offsetof(DrumSynthParams, pad[3].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 38, .name = "noise3", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.65f, .offset = offsetof(DrumSynthParams, pad[3].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 39, .name = "type3", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[3].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 40, .name = "freqmax3", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[3].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 41, .name = "freqmin3", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[3].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 42, .name = "tonedecay3", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[3].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 43, .name = "noisedecay3", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 260.0f, .offset = offsetof(DrumSynthParams, pad[3].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 44, .name = "freqdecay3", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[3].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 45, .name = "cutoffmax3", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[3].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 46, .name = "cutoffmin3", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[3].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 47, .name = "q3", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[3].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 48, .name = "filterdecay3", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[3].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 49, .name = "vol4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(DrumSynthParams, pad[4].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 50, .name = "noise4", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.15f, .offset = offsetof(DrumSynthParams, pad[4].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 51, .name = "type4", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[4].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 52, .name = "freqmax4", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 180.0f, .offset = offsetof(DrumSynthParams, pad[4].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 53, .name = "freqmin4", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 75.0f, .offset = offsetof(DrumSynthParams, pad[4].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 54, .name = "tonedecay4", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 300.0f, .offset = offsetof(DrumSynthParams, pad[4].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 55, .name = "noisedecay4", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 60.0f, .offset = offsetof(DrumSynthParams, pad[4].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 56, .name = "freqdecay4", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 250.0f, .offset = offsetof(DrumSynthParams, pad[4].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 57, .name = "cutoffmax4", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[4].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 58, .name = "cutoffmin4", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[4].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 59, .name = "q4", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[4].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 60, .name = "filterdecay4", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[4].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 61, .name = "vol5", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(DrumSynthParams, pad[5].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 62, .name = "noise5", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.15f, .offset = offsetof(DrumSynthParams, pad[5].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 63, .name = "type5", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[5].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 64, .name = "freqmax5", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 300.0f, .offset = offsetof(DrumSynthParams, pad[5].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 65, .name = "freqmin5", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 140.0f, .offset = offsetof(DrumSynthParams, pad[5].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 66, .name = "tonedecay5", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 220.0f, .offset = offsetof(DrumSynthParams, pad[5].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 67, .name = "noisedecay5", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 60.0f, .offset = offsetof(DrumSynthParams, pad[5].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 68, .name = "freqdecay5", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 180.0f, .offset = offsetof(DrumSynthParams, pad[5].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 69, .name = "cutoffmax5", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[5].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 70, .name = "cutoffmin5", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[5].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 71, .name = "q5", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[5].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 72, .name = "filterdecay5", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 200.0f, .offset = offsetof(DrumSynthParams, pad[5].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 73, .name = "vol6", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.6f, .offset = offsetof(DrumSynthParams, pad[6].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 74, .name = "noise6", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.9f, .offset = offsetof(DrumSynthParams, pad[6].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 75, .name = "type6", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 0.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[6].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 76, .name = "freqmax6", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[6].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 77, .name = "freqmin6", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[6].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 78, .name = "tonedecay6", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[6].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 79, .name = "noisedecay6", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 130.0f, .offset = offsetof(DrumSynthParams, pad[6].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 80, .name = "freqdecay6", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 1.0f, .offset = offsetof(DrumSynthParams, pad[6].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 81, .name = "cutoffmax6", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 5000.0f, .offset = offsetof(DrumSynthParams, pad[6].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 82, .name = "cutoffmin6", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 800.0f, .offset = offsetof(DrumSynthParams, pad[6].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 83, .name = "q6", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 2.0f, .offset = offsetof(DrumSynthParams, pad[6].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 84, .name = "filterdecay6", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 100.0f, .offset = offsetof(DrumSynthParams, pad[6].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 85, .name = "vol7", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.4f, .offset = offsetof(DrumSynthParams, pad[7].vol), .flags = kParamClamp, .label = "Volume" },
            { .id = 86, .name = "noise7", .minValue = 0.0f, .maxValue = 1.0f, .defaultValue = 0.0f, .offset = offsetof(DrumSynthParams, pad[7].noise), .flags = kParamClamp, .label = "Noise" },
            { .id = 87, .name = "type7", .minValue = 0.0f, .maxValue = 3.0f, .defaultValue = 2.0f, .kind = ParamKind::IntRound, .offset = offsetof(DrumSynthParams, pad[7].type), .flags = kParamClamp, .label = "Wave", .choices = kWaves },
            { .id = 88, .name = "freqmax7", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 500.0f, .offset = offsetof(DrumSynthParams, pad[7].freqmax), .flags = kParamClamp, .label = "Freq start", .display = ParamDisplay::Hertz },
            { .id = 89, .name = "freqmin7", .minValue = 0.0f, .maxValue = 1600.0f, .defaultValue = 400.0f, .offset = offsetof(DrumSynthParams, pad[7].freqmin), .flags = kParamClamp, .label = "Freq end", .display = ParamDisplay::Hertz },
            { .id = 90, .name = "tonedecay7", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 30.0f, .offset = offsetof(DrumSynthParams, pad[7].tonedecay), .flags = kParamClamp, .label = "Tone decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 91, .name = "noisedecay7", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[7].noisedecay), .flags = kParamClamp, .label = "Noise decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 92, .name = "freqdecay7", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 20.0f, .offset = offsetof(DrumSynthParams, pad[7].freqdecay), .flags = kParamClamp, .label = "Pitch decay", .display = ParamDisplay::Millis, .logarithmic = true },
            { .id = 93, .name = "cutoffmax7", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10000.0f, .offset = offsetof(DrumSynthParams, pad[7].cutoffmax), .flags = kParamClamp, .label = "Cutoff start", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 94, .name = "cutoffmin7", .minValue = 10.0f, .maxValue = 10000.0f, .defaultValue = 10.0f, .offset = offsetof(DrumSynthParams, pad[7].cutoffmin), .flags = kParamClamp, .label = "Cutoff end", .display = ParamDisplay::Hertz, .logarithmic = true },
            { .id = 95, .name = "q7", .minValue = 0.1f, .maxValue = 20.0f, .defaultValue = 0.707f, .offset = offsetof(DrumSynthParams, pad[7].q), .flags = kParamClamp, .label = "Cutoff Q", .display = ParamDisplay::Decimal, .logarithmic = true },
            { .id = 96, .name = "filterdecay7", .minValue = 1.0f, .maxValue = 2000.0f, .defaultValue = 50.0f, .offset = offsetof(DrumSynthParams, pad[7].filterdecay), .flags = kParamClamp, .label = "Filter decay", .display = ParamDisplay::Millis, .logarithmic = true },
         };
         static_assert(paramTableIdsAreIndices(kParams));

         constexpr PortDescriptor kInputs[] = { { PortType::Note, "Notes" } };
         constexpr PortDescriptor kOutputs[] = { { PortType::Audio, "Out" } };
         constexpr float kAttackSeconds = 0.001f;
         constexpr float kFilterOff = 10000.0f;
         constexpr int kControlSamples = 32; // envelopes are followed in steps of this

         /** Adds the next `numSamples` of a pad's hit to `out`. */
         void renderPad(DrumSynthState::Voice& voice, const DrumSynthParams& params, int pad, float* out, int numSamples, float sampleRate)
         {
            const DrumSynthPadParams& drum = params.pad[pad];
            // Volumes are squared, for a usable taper.
            const float gain = drum.vol * drum.vol * params.vol * params.vol;
            const float noiseLevel = drum.noise * drum.noise;
            const bool filtered = drum.cutoffmax < kFilterOff;
            const float longest = std::max(drum.tonedecay, drum.noisedecay) * 0.001f + kAttackSeconds;
            for (int start = 0; voice.active && start < numSamples; start += kControlSamples)
            {
               const int count = std::min(kControlSamples, numSamples - start);
               const float t0 = static_cast<float>(voice.age) / sampleRate;
               const float t1 = static_cast<float>(voice.age + count) / sampleRate;
               float tone = voice.velocity * DrumSynthModuleAdapter::envelope(t0, drum.tonedecay);
               float noise = voice.velocity * DrumSynthModuleAdapter::envelope(t0, drum.noisedecay);
               const float toneStep = (voice.velocity * DrumSynthModuleAdapter::envelope(t1, drum.tonedecay) - tone) / static_cast<float>(count);
               const float noiseStep = (voice.velocity * DrumSynthModuleAdapter::envelope(t1, drum.noisedecay) - noise) / static_cast<float>(count);
               // The sweeps start at their top and fall with their own decays.
               const float sweep = DrumSynthModuleAdapter::envelope(std::max(t0, kAttackSeconds), drum.freqdecay);
               const float frequency = drum.freqmin + (drum.freqmax - drum.freqmin) * sweep;
               const float increment = std::max(0.0f, std::min(0.5f, frequency / sampleRate));
               if (filtered)
               {
                  const float cutoff = drum.cutoffmin + (drum.cutoffmax - drum.cutoffmin) *
                                                        DrumSynthModuleAdapter::envelope(std::max(t0, kAttackSeconds), drum.filterdecay);
                  voice.filter.SetSampleRate(sampleRate);
                  voice.filter.mF = std::max(10.0f, std::min(cutoff, sampleRate * 0.45f));
                  voice.filter.mQ = drum.q;
                  voice.filter.UpdateFilterCoeff();
               }
               for (int i = 0; i < count; ++i)
               {
                  float sample = 0.0f;
                  if (increment > 0.0f)
                  {
                     sample = dsp::blepSample(dsp::waveformOf(drum.type), voice.phase * dsp::kBlepTwoPi, increment) * tone;
                     voice.phase += increment;
                     voice.phase -= std::floor(voice.phase);
                  }
                  voice.noise ^= voice.noise << 13;
                  voice.noise ^= voice.noise >> 17;
                  voice.noise ^= voice.noise << 5;
                  const float random = (static_cast<float>(voice.noise >> 8) / 8388608.0f - 1.0f) * noise;
                  sample += random * std::fabs(random) * noiseLevel;
                  if (filtered)
                     sample = voice.filter.Filter(sample);
                  out[start + i] += sample * gain;
                  tone += toneStep;
                  noise += noiseStep;
               }
               voice.age += count;
               voice.active = t1 < longest;
            }
         }
      }

      float DrumSynthModuleAdapter::envelope(float seconds, float decayMs)
      {
         if (seconds < kAttackSeconds)
            return seconds / kAttackSeconds;
         const float t = (seconds - kAttackSeconds) / std::max(0.001f, decayMs * 0.001f);
         // exp(-1) is the desktop envelope's curve: a fast fall with a long tail.
         return t >= 1.0f ? 0.0f : 1.0f - std::pow(t, 0.36787944f);
      }

      int DrumSynthModuleAdapter::outputChannelCount(const void* params, const WasmAudioProcessContext& context) const
      {
         (void)params;
         (void)context;
         return 1;
      }

      ParamTable DrumSynthModuleAdapter::paramTable() const
      {
         return kParams;
      }

      std::span<const PortDescriptor> DrumSynthModuleAdapter::inputPorts() const
      {
         return kInputs;
      }

      std::span<const PortDescriptor> DrumSynthModuleAdapter::outputPorts() const
      {
         return kOutputs;
      }

      void DrumSynthModuleAdapter::processAudio(void* runtimeState,
                                                const void* paramsPtr,
                                                float* const* channels,
                                                const WasmAudioProcessContext& context) const
      {
         float* out = channels ? channels[0] : nullptr;
         if (!runtimeState || !paramsPtr || !out)
            return;
         auto& state = stateOf(runtimeState);
         const auto& params = paramsOf(paramsPtr);
         const float sampleRate = std::max(1.0f, context.sampleRate);
         std::fill(out, out + context.numSamples, 0.0f);

         for (int n = 0; context.notes && n < context.noteCount; ++n)
         {
            const WasmNoteEvent& note = context.notes[n];
            if (isExpressionEvent(note) || isPitchBendEvent(note) || !note.isNoteOn || note.pitch < 0 ||
                note.pitch >= kDrumSynthPads)
               continue;
            auto& voice = state.voices[note.pitch];
            if (voice.active)
            {
               state.tail.add(false, [&](float* const* tail, int count)
                              {
                                 std::fill(tail[0], tail[0] + count, 0.0f);
                                 renderPad(voice, params, note.pitch, tail[0], count, sampleRate);
                                 return count;
                              });
            }
            voice.active = true;
            voice.velocity = std::max(0.0f, std::min(1.0f, note.velocity));
            voice.age = 0;
            voice.phase = 0.0f;
            voice.filter.Clear();
         }

         for (int pad = 0; pad < kDrumSynthPads; ++pad)
            renderPad(state.voices[pad], params, pad, out, context.numSamples, sampleRate);
         state.tail.mixInto(channels, 1, context.numSamples);
      }

      BESPOKE_REGISTER_MODULE(DrumSynthModuleAdapter);
   } // namespace wasm
} // namespace bespoke
