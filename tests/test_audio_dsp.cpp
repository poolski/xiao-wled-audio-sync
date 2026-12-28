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

TEST_MAIN(test_noise_measurements_work_below_squelch(); test_noise_measurements_match_band_energy_scale();
          test_pink_reference_holds_for_quiet_input(); test_band_energy_is_mean_of_bins(); test_spectrum_shows_signal_below_squelch(); test_bar_trim_scales_bars(); test_bar_trim_applies_before_the_255_limit();
          test_spectrum_shows_raw_and_corrected_bins();
          test_current_band_energies_follow_last_block();
          test_pink_reference_matches_chain();
          test_1khz_sine_peaks_in_band_7(); test_silence_gives_zero_output();
          test_eq_boost_raises_band_but_not_peak_data(); test_band_energies_follow_signal();
          test_band_energies_are_linear_and_ignore_gain(); test_input_peak_tracks_raw_samples();
          test_concurrent_eq_updates_are_safe();)
