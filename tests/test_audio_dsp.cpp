#include <atomic>
#include <cmath>
#include <thread>

#include "audio_dsp.h"
#include "check.h"
#include "pink_noise.h"

static constexpr float kPi = 3.14159265358979f;

// Feeds `blocks` blocks of a sine (continuous phase) to dsp. amplitude in 16-bit sample units.
static void feed_sine(AudioDsp& dsp, float freq, float amplitude, int blocks) {
  static float buf[AudioDsp::kBlock];
  double phase = 0.0;
  for (int b = 0; b < blocks; b++) {
    for (int i = 0; i < AudioDsp::kBlock; i++) {
      buf[i] = amplitude * (float)std::sin(phase);
      phase += 2.0 * kPi * freq / AudioDsp::kSampleRate;
    }
    dsp.process_block(buf, AudioDsp::kBlock);
  }
}

static void feed_silence(AudioDsp& dsp, int blocks) {
  static float buf[AudioDsp::kBlock] = {};
  for (int b = 0; b < blocks; b++) dsp.process_block(buf, AudioDsp::kBlock);
}

static int loudest_band(const AudioDsp::Output& o) {
  int best = 0;
  for (int i = 1; i < kBands; i++)
    if (o.bands[i] > o.bands[best]) best = i;
  return best;
}

static void test_1khz_sine_peaks_in_band_7() {
  AudioDsp dsp;
  feed_sine(dsp, 1000.0f, 3276.8f, 100);  // -20 dBFS
  AudioDsp::Output o = dsp.output();
  CHECK(loudest_band(o) == 7);
  CHECK(o.bands[7] > 0);
  CHECK_NEAR(o.fftMajorPeak, 1000.0, 43.0);
  CHECK(o.sampleSmth > 1.0f);
}

static void test_silence_gives_zero_output() {
  AudioDsp dsp;
  feed_silence(dsp, 100);
  AudioDsp::Output o = dsp.output();
  CHECK(o.sampleSmth == 0.0f);
  CHECK(!o.peak);
  for (int i = 0; i < kBands; i++) CHECK(o.bands[i] <= 1);
}

static void test_eq_boost_raises_band_but_not_peak_data() {
  AudioDsp flat, boosted;
  AudioDsp::Params quiet;  // AGC off, low gain: keep band 7 below the 255 ceiling
  quiet.agcMode = 0;
  quiet.gain = 1;
  flat.set_params(quiet);
  boosted.set_params(quiet);
  float curve[kBins];
  for (int i = 0; i < kBins; i++) curve[i] = (i >= 19 && i <= 26) ? 4.0f : 1.0f;
  boosted.set_eq_curve(curve);
  feed_sine(flat, 1000.0f, 800.0f, 100);
  feed_sine(boosted, 1000.0f, 800.0f, 100);
  AudioDsp::Output a = flat.output(), b = boosted.output();
  CHECK(a.bands[7] > 0 && a.bands[7] < 240);  // not 0 and below the 255 ceiling
  CHECK(b.bands[7] > a.bands[7]);
  CHECK_NEAR(b.fftMajorPeak, a.fftMajorPeak, 1e-3);
  CHECK_NEAR(b.fftMagnitude, a.fftMagnitude, 1e-3);
}

static void test_band_energies_follow_signal() {
  AudioDsp dsp;
  feed_sine(dsp, 1000.0f, 3276.8f, 50);
  dsp.reset_band_averages();
  feed_sine(dsp, 1000.0f, 3276.8f, 50);
  float avg[kBands];
  dsp.band_energy_averages(avg);
  CHECK(avg[7] > 20.0f * avg[0]);
  CHECK(avg[7] > avg[6] && avg[7] > avg[8]);
}

static void test_band_energies_are_linear_and_ignore_gain() {
  AudioDsp a, b;
  AudioDsp::Params p;
  p.agcMode = 0;
  p.gain = 5;
  b.set_params(p);  // different gain and AGC must not change the energies
  feed_sine(a, 1000.0f, 1000.0f, 60);
  feed_sine(b, 2000.0f * 0.5f, 2000.0f, 60);  // same frequency, double amplitude
  float ea[kBands], eb[kBands];
  a.band_energy_averages(ea);
  b.band_energy_averages(eb);
  CHECK_NEAR(eb[7] / ea[7], 2.0, 0.05);
}

static void test_input_peak_tracks_raw_samples() {
  AudioDsp dsp;
  feed_sine(dsp, 1000.0f, 1000.0f, 5);
  dsp.reset_band_averages();
  feed_sine(dsp, 1000.0f, 32500.0f, 5);
  CHECK(dsp.input_peak() > 32000.0f);
  dsp.reset_band_averages();
  feed_sine(dsp, 1000.0f, 1000.0f, 5);
  CHECK_NEAR(dsp.input_peak(), 1000.0, 1.0);
}

static void test_concurrent_eq_updates_are_safe() {
  AudioDsp dsp;
  std::atomic<bool> stop{false};
  std::thread writer([&] {
    float curve[kBins];
    int n = 0;
    while (!stop) {
      for (int i = 0; i < kBins; i++) curve[i] = (n & 1) ? 2.0f : 0.5f;
      dsp.set_eq_curve(curve);
      n++;
    }
  });
  feed_sine(dsp, 1000.0f, 3276.8f, 300);
  stop = true;
  writer.join();
  AudioDsp::Output o = dsp.output();
  CHECK(!std::isnan(o.sampleSmth));
  CHECK(!std::isnan(o.fftMagnitude));
  CHECK(loudest_band(o) == 7);
}

// The table in eq.cpp must match what this chain produces for pink noise (other seed and level than
// tools/gen_pink_reference.cpp), otherwise calibration would correct towards a wrong target.
static void test_pink_reference_matches_chain() {
  const std::vector<float> pink = make_pink_noise((size_t)(60 * AudioDsp::kSampleRate), 900.0f, 7);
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
  for (int b = 0; b < kBands; b++) CHECK_NEAR(20 * std::log10(e[b]) - mean, pink_reference_db()[b], 0.5);
}

// The FFT must keep enough precision for quiet rooms (relevant for a fixed-point FFT).
static void test_pink_reference_holds_for_quiet_input() {
  const std::vector<float> pink = make_pink_noise((size_t)(60 * AudioDsp::kSampleRate), 30.0f, 7);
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
  for (int b = 0; b < kBands; b++) CHECK_NEAR(20 * std::log10(e[b]) - mean, pink_reference_db()[b], 0.5);
}

static void test_current_band_energies_follow_last_block() {
  AudioDsp dsp;
  feed_sine(dsp, 1000.0f, 1000.0f, 20);
  float e[kBands];
  dsp.band_energies(e);
  CHECK(e[7] > 20.0f * e[0]);
  feed_sine(dsp, 1000.0f, 0.0f, 20);
  dsp.band_energies(e);
  CHECK(e[7] < 1.0f);
}

static void test_bar_trim_scales_bars() {
  AudioDsp flat, trimmed;
  AudioDsp::Params quiet;
  quiet.agcMode = 0;
  quiet.gain = 1;
  flat.set_params(quiet);
  trimmed.set_params(quiet);
  float trim[kBands] = {};
  trim[7] = -6.0206f;  // half
  trimmed.set_bar_trim_db(trim);
  feed_sine(flat, 1000.0f, 800.0f, 100);
  feed_sine(trimmed, 1000.0f, 800.0f, 100);
  AudioDsp::Output a = flat.output(), b = trimmed.output();
  CHECK(a.bands[7] > 20 && a.bands[7] < 240);
  CHECK_NEAR(b.bands[7], a.bands[7] / 2.0, 1.0);
  CHECK(b.bands[6] == a.bands[6]);
}

static void test_bar_trim_applies_before_the_255_limit() {
  AudioDsp flat, trimmed;
  float trim[kBands] = {};
  trim[7] = -12.0f;
  trimmed.set_bar_trim_db(trim);
  feed_sine(flat, 1000.0f, 16000.0f, 100);
  feed_sine(trimmed, 1000.0f, 16000.0f, 100);
  AudioDsp::Output a = flat.output(), b = trimmed.output();
  CHECK(a.bands[7] == 255);
  CHECK(b.bands[7] > 64);  // a value clipped first and trimmed after would give 63
  CHECK(b.bands[7] < 255);
}

static void test_spectrum_shows_raw_and_corrected_bins() {
  AudioDsp dsp;
  float curve[kBins];
  for (int i = 0; i < kBins; i++) curve[i] = (i >= 19 && i <= 26) ? 4.0f : 1.0f;
  dsp.set_eq_curve(curve);
  feed_sine(dsp, 1000.0f, 3276.8f, 20);
  float raw[kBins], corr[kBins];
  dsp.spectrum(raw, corr);
  int best = 1;
  for (int i = 2; i < kBins; i++)
    if (raw[i] > raw[best]) best = i;
  CHECK(best == 23);  // 1000 Hz / 43.07 Hz per bin
  CHECK_NEAR(corr[best] / raw[best], 4.0, 1e-3);
  CHECK_NEAR(corr[100], raw[100], 1e-6);
}

static void test_spectrum_shows_signal_below_squelch() {
  AudioDsp dsp;  // squelch 10: a 1000 Hz sine of amplitude 5 stays below it
  feed_sine(dsp, 1000.0f, 5.0f, 50);
  AudioDsp::Output o = dsp.output();
  for (int i = 0; i < kBands; i++) CHECK(o.bands[i] == 0);
  float raw[kBins], corr[kBins];
  dsp.spectrum(raw, corr);
  CHECK(raw[23] > 10.0f * raw[100]);
  CHECK(raw[23] > 1.0f);
}

// WLED v16.0.1 fftAddAvg(): sum of the bins * 0.0625, divided by the number of bins.
static void test_band_energy_is_mean_of_bins() {
  const std::vector<float> pink = make_pink_noise((size_t)(AudioDsp::kSampleRate), 900.0f, 3);
  AudioDsp dsp;
  for (size_t i = 0; i + AudioDsp::kBlock <= pink.size(); i += AudioDsp::kBlock) dsp.process_block(&pink[i], AudioDsp::kBlock);
  float raw[kBins], corr[kBins], e[kBands];
  dsp.spectrum(raw, corr);
  dsp.band_energies(e);
  for (int b = 0; b < kBands; b++) {
    const BandRange& r = band_ranges()[b];
    double sum = 0;
    for (int i = r.from; i <= r.to; i++) sum += raw[i];
    const double want = sum * 0.0625 * r.factor / (r.to - r.from + 1);
    CHECK_NEAR(e[b], want, 1e-3 * want + 1e-6);
  }
}

static void test_noise_measurements_work_below_squelch() {
  AudioDsp dsp;  // squelch 10: the noise gate stays closed for amplitude 5
  feed_sine(dsp, 1000.0f, 5.0f, 20);
  dsp.reset_band_averages();
  feed_sine(dsp, 1000.0f, 5.0f, 40);
  float noise[kBands], level = 0;
  dsp.noise_measurements(noise, &level);
  CHECK(noise[7] > 0.0f);
  CHECK(noise[7] > 5.0f * noise[0]);
  CHECK_NEAR(level, 5.0, 1.0);
}

// The noise floor must be in the same units as the calibration energies, so they can be compared.
static void test_noise_measurements_match_band_energy_scale() {
  const std::vector<float> pink = make_pink_noise((size_t)(5 * AudioDsp::kSampleRate), 900.0f, 11);
  AudioDsp dsp;
  for (size_t i = 0; i + AudioDsp::kBlock <= pink.size(); i += AudioDsp::kBlock) {
    if (i == 20 * (size_t)AudioDsp::kBlock) dsp.reset_band_averages();
    dsp.process_block(&pink[i], AudioDsp::kBlock);
  }
  float noise[kBands], e[kBands], level = 0;
  dsp.noise_measurements(noise, &level);
  dsp.band_energy_averages(e);
  for (int b = 0; b < kBands; b++) CHECK_NEAR(noise[b] / e[b], 1.0, 0.01);
}

static AudioDsp::Params quiet_params() {
  AudioDsp::Params q;  // AGC off, low gain: keep the bars below the 255 ceiling
  q.agcMode = 0;
  q.gain = 1;
  return q;
}

static void feed_pink(AudioDsp& dsp, float seconds, float amplitude, unsigned seed) {
  const std::vector<float> pink = make_pink_noise((size_t)(seconds * AudioDsp::kSampleRate), amplitude, seed);
  for (size_t i = 0; i + AudioDsp::kBlock <= pink.size(); i += AudioDsp::kBlock) dsp.process_block(&pink[i], AudioDsp::kBlock);
}

// Defaults must keep WLED's fixed factors: rise 0.75 new / 0.25 old, fall (decayTime 1400) 0.83 old.
static void test_default_keep_factors() {
  AudioDsp dsp;
  CHECK_NEAR(dsp.riseKeep(), 0.25, 0.01);
  CHECK_NEAR(dsp.fallKeep(), 0.83, 0.01);
}

// WLED v16.0.1 audio_reactive.cpp lines 678-710, written out independently.
static float wled_scale(float r, int i, int mode) {
  switch (mode) {
    case 1:
      r = r * 0.42f - 8.0f;
      r = r > 1.0f ? logf(r) : 0.0f;
      r *= 0.85f + (float(i) / 18.0f);
      return r * 255.0f / 5.54517744f;
    case 2:
      r = r * 0.30f - 4.0f;
      if (r < 1.0f) r = 0.0f;
      return r * (0.85f + (float(i) / 1.8f));
    case 3:
      r = r * 0.38f - 6.0f;
      r = r > 1.0f ? sqrtf(r) : 0.0f;
      r *= 0.85f + (float(i) / 4.5f);
      return r * 255.0f / 16.0f;
    default:
      return r - 4.0f;
  }
}

static void test_scale_modes_match_wled() {
  const int bands[] = {0, 7, 15};
  const float inputs[] = {0, 5, 30, 200, 1023};
  for (int mode = 0; mode <= 3; mode++)
    for (int b : bands)
      for (float x : inputs) CHECK_NEAR(scale_band(x, b, (uint8_t)mode), wled_scale(x, b, mode), 1e-3);
}

// Captured from the code before rise, fall and scale became settings (commit dff09e4).
static void test_default_bars_unchanged() {
  AudioDsp dsp;
  dsp.set_params(quiet_params());
  feed_pink(dsp, 2.0f, 900.0f, 7);
  const uint8_t loud[kBands] = {72, 113, 151, 158, 133, 122, 101, 106, 121, 152, 135, 134, 140, 184, 207, 213};
  AudioDsp::Output o = dsp.output();
  for (int b = 0; b < kBands; b++) CHECK(o.bands[b] == loud[b]);
  feed_silence(dsp, 3);
  const uint8_t after[kBands] = {50, 81, 109, 113, 90, 77, 52, 52, 62, 89, 65, 57, 56, 101, 119, 121};
  o = dsp.output();
  for (int b = 0; b < kBands; b++) CHECK(o.bands[b] == after[b]);
}

static void test_long_fall_decays_slower() {
  AudioDsp fast, slow;
  AudioDsp::Params p = quiet_params();
  fast.set_params(p);
  p.fallMs = 1000;
  slow.set_params(p);
  feed_pink(fast, 2.0f, 900.0f, 7);
  feed_pink(slow, 2.0f, 900.0f, 7);
  feed_silence(fast, 10);
  feed_silence(slow, 10);
  const uint8_t f = fast.output().bands[3], sl = slow.output().bands[3];
  CHECK(sl > f + 20);
}

static void test_long_rise_rises_slower() {
  AudioDsp fast, slow;
  AudioDsp::Params p = quiet_params();
  fast.set_params(p);
  p.riseMs = 500;
  slow.set_params(p);
  feed_pink(fast, 0.1f, 900.0f, 7);  // 4 blocks
  feed_pink(slow, 0.1f, 900.0f, 7);
  CHECK(fast.output().bands[3] > slow.output().bands[3] + 20);
}

// WLED line 653: FFT_DOWNSCALE applies only when the scaling mode is > 0. Mode 0 bar = avg - 4 without
// the downscale; mode 2 bar = ((0.46 * avg) * 0.30 - 4) * 0.85 for band 0. Both chains are linear up to there.
static void test_downscale_only_when_scaled() {
  AudioDsp none, lin;
  AudioDsp::Params p = quiet_params();
  p.scale = 0;
  none.set_params(p);
  p.scale = 2;
  lin.set_params(p);
  feed_pink(none, 2.0f, 300.0f, 5);
  feed_pink(lin, 2.0f, 300.0f, 5);
  const int b0 = none.output().bands[0];
  const int b2 = lin.output().bands[0];
  CHECK(b0 > 20 && b0 < 250);
  const float avg = b0 + 4.0f;
  const float want = (0.46f * avg * 0.30f - 4.0f) * 0.85f;
  CHECK_NEAR(b2, want, 1.5);
}

static void test_params_are_clamped() {
  AudioDsp dsp;
  AudioDsp::Params p;
  p.riseMs = 1;
  p.fallMs = 9000;
  p.scale = 9;
  dsp.set_params(p);
  CHECK_NEAR(dsp.riseKeep(), expf(-23.22f / 10.0f), 0.001);
  CHECK_NEAR(dsp.fallKeep(), expf(-23.22f / 2000.0f), 0.001);
  feed_pink(dsp, 0.5f, 900.0f, 3);
  AudioDsp ref;
  AudioDsp::Params q = p;
  q.scale = 3;
  q.riseMs = 10;
  q.fallMs = 2000;
  ref.set_params(q);
  feed_pink(ref, 0.5f, 900.0f, 3);
  for (int b = 0; b < kBands; b++) CHECK(dsp.output().bands[b] == ref.output().bands[b]);
}

// One-pole low-pass on a sample block sequence: about -12 dB at 6 kHz for fc = 1.5 kHz.
static void feed_dark_pink(AudioDsp& dsp, float seconds, unsigned seed) {
  std::vector<float> pink = make_pink_noise((size_t)(seconds * AudioDsp::kSampleRate), 2500.0f, seed);
  const float a = 1.0f - std::exp(-2.0f * kPi * 1500.0f / AudioDsp::kSampleRate);
  float y = 0;
  for (float& x : pink) x = (y += a * (x - y));
  for (size_t i = 0; i + AudioDsp::kBlock <= pink.size(); i += AudioDsp::kBlock) dsp.process_block(&pink[i], AudioDsp::kBlock);
}

static float bar_spread(AudioDsp& dsp, float seconds, unsigned seed) {
  // Mean bar per band over `seconds` of dark pink noise, then the standard deviation over the bands.
  double sum[kBands] = {};
  int n = 0;
  for (float t = 0; t < seconds; t += 0.25f, n++) {
    feed_dark_pink(dsp, 0.25f, seed + n);
    AudioDsp::Output o = dsp.output();
    for (int b = 0; b < kBands; b++) sum[b] += o.bands[b];
  }
  double mean = 0;
  for (double& v : sum) mean += (v /= n) / kBands;
  double var = 0;
  for (double v : sum) var += (v - mean) * (v - mean) / kBands;
  return (float)std::sqrt(var);
}

static void test_balance_zero_keeps_bars() {
  AudioDsp dsp;
  AudioDsp::Params p = quiet_params();
  p.balance = 0;
  p.balanceS = 5;
  dsp.set_params(p);
  feed_pink(dsp, 2.0f, 900.0f, 7);
  const uint8_t loud[kBands] = {72, 113, 151, 158, 133, 122, 101, 106, 121, 152, 135, 134, 140, 184, 207, 213};
  AudioDsp::Output o = dsp.output();
  for (int b = 0; b < kBands; b++) CHECK(o.bands[b] == loud[b]);
}

static void test_balance_evens_tilted_input() {
  AudioDsp off, on;
  AudioDsp::Params p = quiet_params();
  p.balanceS = 5;
  off.set_params(p);
  p.balance = 100;
  on.set_params(p);
  feed_dark_pink(off, 15.0f, 21);
  feed_dark_pink(on, 15.0f, 21);
  const float sOff = bar_spread(off, 5.0f, 40), sOn = bar_spread(on, 5.0f, 40);
  CHECK(sOff > 20.0f);
  CHECK(sOn < 0.5f * sOff);
}

static void test_balance_gain_limits() {
  AudioDsp dsp;
  AudioDsp::Params p = quiet_params();
  p.balance = 100;
  p.balanceS = 5;
  dsp.set_params(p);
  feed_dark_pink(dsp, 15.0f, 3);
  float g[kBands];
  dsp.balance_gains(g);
  bool boosted = false;
  for (int b = 0; b < kBands; b++) {
    CHECK(g[b] >= 0.25f - 1e-4f && g[b] <= 4.0f + 1e-4f);
    boosted = boosted || g[b] > 1.5f;
  }
  CHECK(boosted);
}

// Pure gain rule: after the gains, every band gives the same bar (the mean of the bars that the levels give),
// in every scaling mode. Strength scales the gain in dB; gains stay in -12..+12 dB; near-empty bands are not lifted.
static void test_balance_gain_rule() {
  float level[kBands], g[kBands];
  for (int b = 0; b < kBands; b++) level[b] = 150.0f * std::pow(10.0f, -0.4f * b / 15.0f);  // 8 dB tilt
  for (uint8_t mode = 0; mode <= 3; mode++) {
    compute_balance_gains(level, 1.0f, mode, g);
    float target = 0;
    for (int b = 0; b < kBands; b++) target += scale_band(level[b], b, mode) / kBands;
    float half[kBands];
    compute_balance_gains(level, 0.5f, mode, half);
    int free = 0;
    for (int b = 0; b < kBands; b++) {
      const float db = 20 * std::log10(g[b]);
      if (std::fabs(db) > 11.9f) continue;  // at the ±12 dB limit: cannot reach the target
      free++;
      CHECK_NEAR(scale_band(level[b] * g[b], b, mode), target, 0.01 * target + 0.5);
      CHECK_NEAR(20 * std::log10(half[b]), 0.5 * db, 0.05);
    }
    CHECK(free >= 8);
  }

  for (int b = 0; b < kBands; b++) level[b] = 150.0f;
  level[5] = 1.5f;     // 40 dB below the others: near-empty, no lift
  level[6] = 1000.0f;  // far above: cut, limited to -12 dB
  compute_balance_gains(level, 1.0f, 3, g);
  CHECK_NEAR(g[5], 1.0, 1e-3);
  CHECK_NEAR(g[6], 0.2512, 1e-3);
  for (int b = 0; b < kBands; b++) CHECK(g[b] >= 0.2511f && g[b] <= 3.982f);

  for (int b = 0; b < kBands; b++) level[b] = 0.0f;  // nothing measured yet
  compute_balance_gains(level, 1.0f, 3, g);
  for (int b = 0; b < kBands; b++) CHECK_NEAR(g[b], 1.0, 1e-6);
}

static void test_balance_holds_when_gate_closed() {
  AudioDsp dsp;
  AudioDsp::Params p = quiet_params();
  p.balance = 100;
  p.balanceS = 5;
  dsp.set_params(p);
  feed_dark_pink(dsp, 15.0f, 5);
  // The gate closes when the smoothed volume falls below the squelch, a moment after the sound stops.
  float before[kBands], after[kBands];
  feed_silence(dsp, (int)(2.0f * AudioDsp::kSampleRate / AudioDsp::kBlock));
  dsp.balance_gains(before);
  feed_silence(dsp, (int)(20.0f * AudioDsp::kSampleRate / AudioDsp::kBlock));
  dsp.balance_gains(after);
  for (int b = 0; b < kBands; b++) CHECK_NEAR(after[b], before[b], 0.01 * before[b]);
}

// The balance work is spread over BalanceSolver::kSteps blocks; the result equals the one-pass computation.
static void test_balance_solver_matches_full() {
  float level[kBands];
  for (int b = 0; b < kBands; b++) level[b] = 40.0f * std::pow(10.0f, (float)((b * 7) % 11 - 5) / 10.0f);
  level[9] = 0.001f;  // near-empty band
  for (uint8_t mode = 0; mode <= 3; mode++) {
    float ref[kBands], got[kBands];
    compute_balance_gains(level, 0.7f, mode, ref);
    BalanceSolver solver;
    int calls = 0;
    bool done = false;
    while (!done && calls < 20) {
      done = solver.step(level, 0.7f, mode, got);
      calls++;
    }
    CHECK(done && calls == BalanceSolver::kSteps);
    for (int b = 0; b < kBands; b++) CHECK_NEAR(got[b], ref[b], 1e-5);
  }
  float zero[kBands] = {}, got[kBands];
  BalanceSolver solver;
  CHECK(solver.step(zero, 1.0f, 3, got));  // nothing measured: gains 1 at once
  for (int b = 0; b < kBands; b++) CHECK_NEAR(got[b], 1.0, 1e-6);
}

TEST_MAIN(test_balance_solver_matches_full();
          test_balance_zero_keeps_bars(); test_balance_evens_tilted_input(); test_balance_gain_limits();
          test_balance_gain_rule(); test_balance_holds_when_gate_closed();
          test_default_keep_factors(); test_scale_modes_match_wled(); test_default_bars_unchanged();
          test_long_fall_decays_slower(); test_long_rise_rises_slower(); test_downscale_only_when_scaled();
          test_params_are_clamped();
          test_noise_measurements_work_below_squelch(); test_noise_measurements_match_band_energy_scale();
          test_pink_reference_holds_for_quiet_input(); test_band_energy_is_mean_of_bins(); test_spectrum_shows_signal_below_squelch(); test_bar_trim_scales_bars(); test_bar_trim_applies_before_the_255_limit();
          test_spectrum_shows_raw_and_corrected_bins();
          test_current_band_energies_follow_last_block();
          test_pink_reference_matches_chain();
          test_1khz_sine_peaks_in_band_7(); test_silence_gives_zero_output();
          test_eq_boost_raises_band_but_not_peak_data(); test_band_energies_follow_signal();
          test_band_energies_are_linear_and_ignore_gain(); test_input_peak_tracks_raw_samples();
          test_concurrent_eq_updates_are_safe();)
