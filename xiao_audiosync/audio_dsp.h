// WLED AudioReactive sound processing (sender side), ported from WLED v16.0.1, with a
// spectrum EQ applied to the FFT bins before the 16-band mapping.
#pragma once
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "eq.h"

// WLED's bar scaling (FFTScalingMode) of one band, after the smoothing and before the post gain, trims
// and the 0..255 limit. mode: 0 none, 1 log, 2 linear, 3 square root.
float scale_band(float avg, int band, uint8_t mode);

// Adaptive balance gains from the slow band levels (energies before scaling). The target is one bar height
// for all bands: the mean of the bars that the levels give with scale_band(). Each band gets the gain that
// gives the target bar (the inverse of scale_band), raised to strength (0..1), limited to -12..+12 dB.
// WLED's scaling lifts high bands by up to 4.2x, so equal energies would not give equal bars. The lift fades
// out for bands 18..30 dB below the geometric mean level, so near-empty bands are not pushed up.
// All levels 0: gains 1.
void compute_balance_gains(const float level[kBands], float strength, uint8_t mode, float out[kBands]);

// compute_balance_gains() spread over kSteps calls, one per audio block, to keep the slow math (no FPU) out
// of any single block. The levels are copied at the first step. step() returns true and writes out when a
// new set of gains is ready (at once, with gains 1, while all levels are 0).
class BalanceSolver {
 public:
  static constexpr int kSteps = 6;
  bool step(const float level[kBands], float strength, uint8_t mode, float out[kBands]);

 private:
  int step_ = 0;
  float rawLevel_[kBands], level_[kBands], db_[kBands], bar_[kBands], gain_[kBands];
  float strength_ = 0, meanDb_ = 0, target_ = 1;
  uint8_t mode_ = 0;
};

class AudioDsp {
 public:
  static constexpr int kBlock = 512;
  static constexpr float kSampleRate = 22050.0f;

  struct Params {
    uint8_t squelch = 10;
    uint8_t gain = 60;
    uint8_t agcMode = 1;  // 0 off, 1 normal, 2 vivid, 3 lazy
    uint8_t inputLevel = 128;
    // Bar smoothing time constants. The defaults give WLED's fixed factors (0.75 new on rise, 0.83 old on
    // fall at decayTime 1400). Clamped to 10..500 and 50..2000 ms.
    uint16_t riseMs = 17;
    uint16_t fallMs = 125;
    uint8_t scale = 3;  // WLED FFTScalingMode: 0 none, 1 log, 2 linear, 3 square root
    // Adaptive balance: each band moves around its own recent level. 0..100 % strength (0: off, as WLED),
    // follower time constant 5..60 s.
    uint8_t balance = 0;
    uint8_t balanceS = 15;
  };

  // Values as WLED's transmitAudioData() would send them.
  struct Output {
    float sampleRaw;
    float sampleSmth;
    bool peak;
    uint8_t bands[kBands];
    float fftMagnitude;
    float fftMajorPeak;
  };

  AudioDsp();

  void set_params(const Params& p);
  void set_eq_curve(const float curve[kBins]);
  // Per-band gain on the sent 0..255 bars, applied before their limit.
  void set_bar_trim_db(const float trimDb[kBands]);

  // samples: I2S 32-bit value / 65536 (16-bit range, fractional bits kept, as WLED's I2SSource).
  void process_block(const float* samples, size_t n);

  // Returns the latest values and clears the peak flag (WLED resets it after each send).
  Output output();

  // Calibration measurements since the last reset_band_averages():
  // mean linear energy per band (band sums after the mapping, before pink factors, gain, AGC and
  // scaling; only blocks with the noise gate open count), and the largest raw input sample.
  void band_energy_averages(float out[kBands]) const;
  // Linear band energies of the last block (same point in the chain as band_energy_averages).
  void band_energies(float out[kBands]) const;
  float input_peak() const;
  // Noise floor measurements since the last reset_band_averages(), for all blocks (the noise gate does
  // not apply): mean band energies in the units of band_energy_averages (EQ curve not applied), and the
  // peak of the smoothed level that the squelch is compared with.
  void noise_measurements(float bandOut[kBands], float* levelPeak) const;
  // FFT magnitudes of the last block: as measured, and with the EQ curve applied.
  void spectrum(float raw[kBins], float corrected[kBins]) const;
  void reset_band_averages();

  // Linear per-band gains of the adaptive balance now in use (1 when balance is 0).
  void balance_gains(float out[kBands]) const;

  // Per-block factors of the bar smoothing (the share of the old value that stays), for tests.
  float riseKeep() const;
  float fallKeep() const;

 private:
  void mic_filter(float* buf, int n);
  void get_sample();
  void agc_avg(unsigned long timeMs);
  void fft_and_bands();
  void post_process(bool noiseGateOpen);

  mutable std::mutex mutex_;
  Params params_;
  float curve_[kBins];
  float barTrim_[kBands];
  float riseKeep_;
  float fallKeep_;
  float balanceA_ = 0;              // follower step per block
  float balanceLevel_[kBands] = {};  // slow level of each band after gain, while the gate is open
  float balanceGain_[kBands];
  BalanceSolver balanceSolver_;

  float window_[kBlock];
  float buf_[kBlock];
  int16_t window16_[kBlock];
  int16_t fftBuf_[2 * kBlock];  // interleaved re, im
  float mag_[kBins] = {};   // FFT magnitudes as WLED uses them: zero while the noise gate is closed
  float spec_[kBins] = {};  // FFT magnitudes always, also below the squelch (noise floor)

  // runMicFilter state
  float lastVals_[2] = {0, 0};
  float lowfilt_ = 0;

  // getSample / agcAvg state
  float micDataReal_ = 0;
  double micLev_ = 0;
  float expAdjF_ = 0;
  float sampleReal_ = 0;
  int16_t sampleRaw_ = 0;
  float sampleAvg_ = 0;
  double sampleMax_ = 0;
  float multAgc_ = 1;
  float sampleAgc_ = 0;
  int16_t rawSampleAgc_ = 0;
  double controlIntegrated_ = 0;
  int lastSoundAgc_ = -1;
  unsigned long agcLastTime_ = 0;

  // FFT results
  float fftCalc_[kBands] = {};
  float fftAvg_[kBands] = {};
  uint8_t fftResult_[kBands] = {};
  float fftMajorPeak_ = 1;
  float fftMagnitude_ = 0.001f;
  float myMagnitude_ = 0.001f;

  // peaks and time
  bool udpSamplePeak_ = false;
  unsigned long timeOfPeak_ = 0;
  double nowMs_ = 0;
  double loopRemainderMs_ = 0;

  // calibration
  double bandSum_[kBands] = {};
  unsigned long bandCount_ = 0;
  float inputPeak_ = 0;
  float bandEnergy_[kBands] = {};
  double noiseSum_[kBands] = {};
  unsigned long noiseCount_ = 0;
  float levelSmth_ = 0;  // getSample()'s smoothed level without the squelch
  float levelPeak_ = 0;  // fftCalc_ before post-processing; fftCalc_ is changed in place
};
