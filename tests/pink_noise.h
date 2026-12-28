// Deterministic pink noise (Paul Kellet's "economy" filter on seeded white noise), for tests and for
// generating the calibration reference table.
#pragma once
#include <cmath>
#include <random>
#include <vector>

inline std::vector<float> make_pink_noise(size_t n, float rms, unsigned seed = 1) {
  std::mt19937 rng(seed);
  std::uniform_real_distribution<float> white(-1.0f, 1.0f);
  std::vector<float> out(n);
  float b0 = 0, b1 = 0, b2 = 0;
  double sumSq = 0;
  for (size_t i = 0; i < n; i++) {
    const float w = white(rng);
    b0 = 0.99765f * b0 + w * 0.0990460f;
    b1 = 0.96300f * b1 + w * 0.2965164f;
    b2 = 0.57000f * b2 + w * 1.0526913f;
    out[i] = b0 + b1 + b2 + w * 0.1848f;
    sumSq += out[i] * out[i];
  }
  const float scale = rms / (float)std::sqrt(sumSq / n);
  for (float& v : out) v *= scale;
  return out;
}
