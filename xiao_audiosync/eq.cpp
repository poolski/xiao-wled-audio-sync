#include "eq.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace {
constexpr int kFftSize = 512;
constexpr float kMaxCalDb = 12.0f;
constexpr float kPi = 3.14159265358979f;

constexpr BandRange kBandRanges[kBands] = {
    {1, 2, 1.0f},     {2, 3, 1.0f},     {3, 5, 1.0f},     {5, 7, 1.0f},     {7, 10, 1.0f},  {10, 13, 1.0f},
    {13, 19, 1.0f},   {19, 26, 1.0f},   {26, 33, 1.0f},   {33, 44, 1.0f},   {44, 56, 1.0f}, {56, 70, 1.0f},
    {70, 86, 1.0f},   {86, 104, 1.0f},  {104, 165, 0.88f}, {165, 215, 0.70f},
};

constexpr float kPinkReferenceDb[kBands] = {7.08f, 7.85f, 7.73f, 6.52f, 4.93f, 3.54f, 2.23f, 1.03f,
                                            0.10f, -0.93f, -2.17f, -3.42f, -4.75f, -6.10f, -9.60f, -14.04f};
constexpr float kClipLevel = 32000.0f;

struct Biquad {
  double b0, b1, b2, a0, a1, a2;
};

Biquad design(const EqFilter& f, float sampleRate) {
  const double A = std::pow(10.0, f.gainDb / 40.0);
  const double w0 = 2.0 * kPi * f.freqHz / sampleRate;
  const double cw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * f.q);
  const double sa = 2.0 * std::sqrt(A) * alpha;
  switch (f.type) {
    case FilterType::LowShelf:
      return {A * ((A + 1) - (A - 1) * cw + sa), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - sa),
              (A + 1) + (A - 1) * cw + sa,       -2 * ((A - 1) + (A + 1) * cw),     (A + 1) + (A - 1) * cw - sa};
    case FilterType::HighShelf:
      return {A * ((A + 1) + (A - 1) * cw + sa), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - sa),
              (A + 1) - (A - 1) * cw + sa,       2 * ((A - 1) - (A + 1) * cw),       (A + 1) - (A - 1) * cw - sa};
    case FilterType::Peaking:
    default:
      return {1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw, 1 - alpha / A};
  }
}
}  // namespace

const BandRange* band_ranges() { return kBandRanges; }

const float* pink_reference_db() { return kPinkReferenceDb; }

float filter_magnitude(const EqFilter& f, float freqHz, float sampleRate) {
  const Biquad q = design(f, sampleRate);
  const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * freqHz / sampleRate);
  const std::complex<double> z2 = z1 * z1;
  return (float)std::abs((q.b0 + q.b1 * z1 + q.b2 * z2) / (q.a0 + q.a1 * z1 + q.a2 * z2));
}

void build_bin_curve(const EqFilter filters[kEqFilters], const float bandCalDb[kBands], float sampleRate,
                     float out[kBins]) {
  for (int i = 0; i < kBins; i++) {
    const float freq = i * sampleRate / kFftSize;
    float gain = 1.0f;
    for (int k = 0; k < kEqFilters; k++)
      if (filters[k].enabled) gain *= filter_magnitude(filters[k], freq, sampleRate);

    float calSum = 0.0f;
    int calCount = 0;
    for (int b = 0; b < kBands; b++) {
      if (i >= kBandRanges[b].from && i <= kBandRanges[b].to) {
        calSum += bandCalDb[b];
        calCount++;
      }
    }
    const float calDb = calCount ? calSum / calCount : 0.0f;
    out[i] = gain * std::pow(10.0f, calDb / 20.0f);
  }
}

CalResult compute_calibration(const float measuredBandEnergy[kBands], float inputPeak, float outBandCalDb[kBands],
                              const float* noiseFloor, int* failedBand) {
  if (inputPeak >= kClipLevel) return CalResult::Clipping;
  if (noiseFloor) {
    const float minRatio = std::pow(10.0f, kMinSnrDb / 20.0f);
    for (int b = 0; b < kBands; b++) {
      if (measuredBandEnergy[b] < noiseFloor[b] * minRatio) {
        if (failedBand) *failedBand = b;
        return CalResult::BelowNoise;
      }
    }
  }
  float db[kBands];
  float mean = 0.0f;
  for (int b = 0; b < kBands; b++) {
    const int bins = kBandRanges[b].to - kBandRanges[b].from + 1;
    if (measuredBandEnergy[b] * bins < 1.0f) return CalResult::TooQuiet;  // band energies are bin means
    db[b] = 20.0f * std::log10(measuredBandEnergy[b]);
    mean += db[b] / kBands;
  }
  for (int b = 0; b < kBands; b++)
    outBandCalDb[b] = std::clamp(kPinkReferenceDb[b] - (db[b] - mean), -kMaxCalDb, kMaxCalDb);
  return CalResult::Ok;
}
