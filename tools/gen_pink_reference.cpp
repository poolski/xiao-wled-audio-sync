// Prints the calibration reference: the shape (dB relative to the mean) of the linear band energies that
// the ported WLED chain produces for ideal pink noise. Paste the output into eq.cpp (kPinkReferenceDb).
//
// Build: c++ -std=c++17 -O2 -I../xiao_audiosync -I../tests -o gen_pink_reference gen_pink_reference.cpp
//        ../xiao_audiosync/audio_dsp.cpp ../xiao_audiosync/eq.cpp
#include <cmath>
#include <cstdio>

#include "audio_dsp.h"
#include "pink_noise.h"

int main() {
  const std::vector<float> pink = make_pink_noise((size_t)(120 * AudioDsp::kSampleRate), 450.0f);
  AudioDsp dsp;
  bool reset = false;
  for (size_t i = 0; i + AudioDsp::kBlock <= pink.size(); i += AudioDsp::kBlock) {
    if (!reset && i > 2 * AudioDsp::kSampleRate) {
      dsp.reset_band_averages();
      reset = true;
    }
    dsp.process_block(&pink[i], AudioDsp::kBlock);
  }
  float e[kBands];
  dsp.band_energy_averages(e);
  double mean = 0;
  for (float v : e) mean += 20 * std::log10(v) / kBands;
  std::printf("constexpr float kPinkReferenceDb[kBands] = {");
  for (int b = 0; b < kBands; b++) std::printf("%s%.2ff", b ? ", " : "", 20 * std::log10(e[b]) - mean);
  std::printf("};\n");
  return 0;
}
