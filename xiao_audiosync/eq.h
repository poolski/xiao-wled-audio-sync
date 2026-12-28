// Spectrum EQ: parametric filters and pink-noise calibration, applied as a gain per FFT bin
// before WLED's 16-band mapping.
#pragma once
#include <cstdint>

constexpr int kEqFilters = 5;
constexpr int kBands = 16;
constexpr int kBins = 256;  // useful half of the 512-point FFT

enum class FilterType : uint8_t { LowShelf, Peaking, HighShelf };

struct EqFilter {
  bool enabled;
  FilterType type;
  float freqHz;
  float gainDb;
  float q;
};

// One GEQ band: inclusive FFT bin range and WLED's extra damping factor.
// Neighbouring bands share their edge bins, as in WLED.
struct BandRange {
  int from;
  int to;
  float factor;
};

// WLED v16.0.1 mapping for 22050 Hz, 512-point FFT, band-pass off (generic I2S mic).
const BandRange* band_ranges();

// Linear magnitude of an RBJ Audio-EQ-Cookbook biquad at freqHz. Ignores f.enabled.
float filter_magnitude(const EqFilter& f, float freqHz, float sampleRate);

// Per-bin gain: product of the enabled filters at the bin centre, times the calibration.
// bandCalDb is a correction of the displayed (sqrt-scaled) band value, so the bin gain is
// 10^(2*dB/20). A bin shared by two bands uses the mean of their dB values.
void build_bin_curve(const EqFilter filters[kEqFilters], const float bandCalDb[kBands], float sampleRate,
                     float out[kBins]);

enum class CalResult { Ok, TooQuiet, Clipping };

// Correction per band (dB, clamped to +-12) that brings each measured band value to the mean
// level of all 16 in dB. Refuses if any band is below 1 (silence) or at the 254 ceiling.
CalResult compute_calibration(const float measuredBandAvg[kBands], float outBandCalDb[kBands]);
