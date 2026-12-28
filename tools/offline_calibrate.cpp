// Runs the firmware's DSP and calibration on a recording made with capture_usb_audio.py.
//
//   offline_calibrate FILE.raw
//
// Prints the raw level, the filtered level that squelch compares against, and the pink-noise calibration
// (option A: linear band energies vs the ideal-pink reference), then re-measures with the correction
// applied to check the +-3 dB acceptance.
//
// Build: c++ -std=c++17 -O2 -I../xiao_audiosync -o offline_calibrate offline_calibrate.cpp
//        ../xiao_audiosync/audio_dsp.cpp ../xiao_audiosync/eq.cpp
#include <cmath>
#include <cstdio>
#include <vector>

#include "audio_dsp.h"
#include "eq.h"

static std::vector<float> load(const char* path) {
  std::vector<float> out;
  FILE* f = std::fopen(path, "rb");
  if (!f) return out;
  int16_t s;
  while (std::fread(&s, sizeof(s), 1, f) == 1) out.push_back((float)s);
  std::fclose(f);
  return out;
}

// Band energies over the recording after a 2 s settle, with the given EQ curve.
static void measure(const std::vector<float>& audio, const float curve[kBins], float energy[kBands], float* peak) {
  AudioDsp dsp;
  dsp.set_eq_curve(curve);
  bool reset = false;
  for (size_t i = 0; i + AudioDsp::kBlock <= audio.size(); i += AudioDsp::kBlock) {
    if (!reset && i > 2 * AudioDsp::kSampleRate) {
      dsp.reset_band_averages();
      reset = true;
    }
    dsp.process_block(&audio[i], AudioDsp::kBlock);
  }
  dsp.band_energy_averages(energy);
  *peak = dsp.input_peak();
}

// Shape error (dB) of the energies against the pink reference; returns the worst absolute error.
static float shape_error(const float e[kBands], float err[kBands]) {
  double mean = 0;
  for (int b = 0; b < kBands; b++) mean += 20 * std::log10(std::fmax(e[b], 1e-6f)) / kBands;
  float worst = 0;
  for (int b = 0; b < kBands; b++) {
    err[b] = (float)(20 * std::log10(std::fmax(e[b], 1e-6f)) - mean) - pink_reference_db()[b];
    worst = std::fmax(worst, std::fabs(err[b]));
  }
  return worst;
}

static void print_bands(const char* label, const float v[kBands]) {
  std::printf("%-14s", label);
  for (int b = 0; b < kBands; b++) std::printf("%6.1f", v[b]);
  std::printf("\n");
}

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s FILE.raw\n", argv[0]);
    return 2;
  }
  const std::vector<float> audio = load(argv[1]);
  if (audio.size() < 5 * AudioDsp::kSampleRate) {
    std::fprintf(stderr, "recording too short or unreadable\n");
    return 2;
  }

  double sumSq = 0, mean = 0;
  for (float s : audio) mean += s;
  mean /= audio.size();
  for (float s : audio) sumSq += (s - mean) * (s - mean);
  const double rms = std::sqrt(sumSq / audio.size());
  std::printf("raw: rms %.1f (16-bit units), %.1f dBFS\n", rms, 20 * std::log10(rms / 32768.0));

  // Squelch compares WLED's filtered level (expAdjF) with the threshold. With gain 0, AGC off and
  // squelch 0, sampleSmth is expAdjF/16 smoothed, so 16 * sampleSmth shows the level squelch must exceed.
  {
    AudioDsp dsp;
    AudioDsp::Params p;
    p.gain = 0;
    p.agcMode = 0;
    p.squelch = 0;
    dsp.set_params(p);
    float lvlMax = 0, lvlSum = 0;
    int n = 0;
    for (size_t i = 0; i + AudioDsp::kBlock <= audio.size(); i += AudioDsp::kBlock) {
      dsp.process_block(&audio[i], AudioDsp::kBlock);
      if (i < (size_t)(2 * AudioDsp::kSampleRate)) continue;
      const float lvl = 16.0f * dsp.output().sampleSmth;
      lvlMax = std::fmax(lvlMax, lvl);
      lvlSum += lvl;
      n++;
    }
    std::printf("filtered level for squelch: mean %.1f, max %.1f\n", n ? lvlSum / n : 0.0f, lvlMax);
  }

  EqFilter flat[kEqFilters] = {};
  float cal[kBands] = {};
  float curve[kBins], energy[kBands], err[kBands], peak;

  build_bin_curve(flat, cal, AudioDsp::kSampleRate, curve);
  measure(audio, curve, energy, &peak);
  float worst = shape_error(energy, err);
  std::printf("\nbefore calibration (input peak %.0f)\n", peak);
  print_bands("error vs pink", err);
  std::printf("worst %.1f dB\n", worst);

  const CalResult r = compute_calibration(energy, peak, cal);
  if (r != CalResult::Ok) {
    std::printf("calibration refused: %s\n", r == CalResult::TooQuiet ? "too quiet" : "clipping");
    return 1;
  }
  print_bands("cal dB", cal);

  build_bin_curve(flat, cal, AudioDsp::kSampleRate, curve);
  measure(audio, curve, energy, &peak);
  worst = shape_error(energy, err);
  std::printf("\nafter calibration\n");
  print_bands("error vs pink", err);
  std::printf("worst %.1f dB -> %s (acceptance +-3 dB)\n", worst, worst <= 3.0f ? "PASS" : "FAIL");
  return worst <= 3.0f ? 0 : 1;
}
