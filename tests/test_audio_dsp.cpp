#include <atomic>
#include <cmath>
#include <thread>

#include "audio_dsp.h"
#include "check.h"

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
  feed_sine(flat, 1000.0f, 100.0f, 100);
  feed_sine(boosted, 1000.0f, 100.0f, 100);
  AudioDsp::Output a = flat.output(), b = boosted.output();
  CHECK(a.bands[7] > 0 && a.bands[7] < 240);  // not 0 and below the 255 ceiling
  CHECK(b.bands[7] > a.bands[7]);
  CHECK_NEAR(b.fftMajorPeak, a.fftMajorPeak, 1e-3);
  CHECK_NEAR(b.fftMagnitude, a.fftMagnitude, 1e-3);
}

static void test_band_averages_follow_signal() {
  AudioDsp dsp;
  feed_sine(dsp, 1000.0f, 3276.8f, 50);
  dsp.reset_band_averages();
  feed_sine(dsp, 1000.0f, 3276.8f, 50);
  float avg[kBands];
  dsp.band_averages(avg);
  CHECK(avg[7] > 1.0f);
  CHECK(avg[7] > avg[0]);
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

TEST_MAIN(test_1khz_sine_peaks_in_band_7(); test_silence_gives_zero_output();
          test_eq_boost_raises_band_but_not_peak_data(); test_band_averages_follow_signal();
          test_concurrent_eq_updates_are_safe();)
