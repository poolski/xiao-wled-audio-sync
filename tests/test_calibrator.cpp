#include <cmath>
#include <string>

#include "calibrator.h"
#include "check.h"

static void reference_energies(float level, float out[kBands]) {
  for (int b = 0; b < kBands; b++) out[b] = level * std::pow(10.0f, pink_reference_db()[b] / 20.0f);
}

static void test_idle_until_started() {
  Calibrator c;
  CHECK(c.state() == Calibrator::State::Idle);
  CHECK(c.update(5000) == Calibrator::Step::None);
}

static void test_settles_then_measures_then_finishes() {
  Calibrator c;
  c.start(1000);
  CHECK(c.state() == Calibrator::State::Running);
  CHECK(c.update(1999) == Calibrator::Step::None);
  CHECK(c.update(2000) == Calibrator::Step::ResetAverages);
  CHECK(c.update(2001) == Calibrator::Step::None);
  CHECK_NEAR(c.progress(6500), 0.5, 0.01);  // 5.5 s of 11 s
  CHECK(c.update(11999) == Calibrator::Step::None);
  CHECK(c.update(12000) == Calibrator::Step::Finish);
  CHECK(c.update(12001) == Calibrator::Step::None);  // Finish is reported once
}

static void test_finish_ok_gives_correction() {
  Calibrator c;
  c.start(0);
  float e[kBands], cal[kBands];
  reference_energies(400.0f, e);
  e[3] *= 0.5f;
  CHECK(c.finish(e, 3000.0f, cal));
  CHECK(c.state() == Calibrator::State::Done);
  CHECK(cal[3] > 5.0f);
}

static void test_finish_too_quiet_is_error_with_message() {
  Calibrator c;
  c.start(0);
  float e[kBands], cal[kBands] = {};
  reference_energies(400.0f, e);
  e[0] = 0.1f;
  CHECK(!c.finish(e, 3000.0f, cal));
  CHECK(c.state() == Calibrator::State::Error);
  CHECK(std::string(c.message()).find("quiet") != std::string::npos);
}

static void test_finish_clipping_is_error_with_message() {
  Calibrator c;
  c.start(0);
  float e[kBands], cal[kBands] = {};
  reference_energies(400.0f, e);
  CHECK(!c.finish(e, 32767.0f, cal));
  CHECK(std::string(c.message()).find("loud") != std::string::npos);
}

static void test_silence_run_measures_5_s() {
  Calibrator c;
  c.start(1000, Calibrator::Mode::Silence);
  CHECK(c.mode() == Calibrator::Mode::Silence);
  CHECK(c.update(2000) == Calibrator::Step::ResetAverages);
  CHECK_NEAR(c.progress(4000), 0.5, 0.01);  // 3 s of 6 s
  CHECK(c.update(6999) == Calibrator::Step::None);
  CHECK(c.update(7000) == Calibrator::Step::Finish);
}

static void test_finish_silence() {
  Calibrator c;
  c.start(0, Calibrator::Mode::Silence);
  CHECK(c.finish_silence(200.0f));
  CHECK(c.state() == Calibrator::State::Done);
  CHECK(std::string(c.message()).find("Noise floor") != std::string::npos);
  c.start(0, Calibrator::Mode::Silence);
  CHECK(!c.finish_silence(32767.0f));
  CHECK(c.state() == Calibrator::State::Error);
}

static void test_finish_below_noise_names_the_band() {
  Calibrator c;
  c.start(0);
  CHECK(c.mode() == Calibrator::Mode::Pink);
  float e[kBands], noise[kBands], cal[kBands] = {};
  reference_energies(400.0f, e);
  for (int b = 0; b < kBands; b++) noise[b] = e[b] / 10.0f;
  noise[15] = e[15];
  CHECK(!c.finish(e, 3000.0f, cal, noise));
  CHECK(c.state() == Calibrator::State::Error);
  CHECK(std::string(c.message()).find("band 15") != std::string::npos);
  CHECK(std::string(c.message()).find("noise") != std::string::npos);
}

static void test_restart_while_running() {
  Calibrator c;
  c.start(0);
  c.update(1000);
  c.start(5000);
  CHECK(c.update(5999) == Calibrator::Step::None);
  CHECK(c.update(6000) == Calibrator::Step::ResetAverages);
}

static void test_cancel_returns_to_idle() {
  Calibrator c;
  c.start(0);
  c.cancel();
  CHECK(c.state() == Calibrator::State::Idle);
  CHECK(c.update(20000) == Calibrator::Step::None);
}

TEST_MAIN(test_idle_until_started(); test_settles_then_measures_then_finishes(); test_finish_ok_gives_correction();
          test_finish_too_quiet_is_error_with_message(); test_finish_clipping_is_error_with_message();
          test_restart_while_running(); test_cancel_returns_to_idle(); test_silence_run_measures_5_s();
          test_finish_silence(); test_finish_below_noise_names_the_band();)
