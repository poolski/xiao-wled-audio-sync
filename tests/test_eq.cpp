#include <cmath>

#include "check.h"
#include "eq.h"

static constexpr float kRate = 22050.0f;

static EqFilter off() { return EqFilter{false, FilterType::Peaking, 1000.0f, 0.0f, 1.0f}; }

static void test_band_ranges_match_wled_22050_mapping() {
  const BandRange* r = band_ranges();
  CHECK(r[0].from == 1 && r[0].to == 2);
  CHECK(r[3].from == 5 && r[3].to == 7);
  CHECK(r[7].from == 19 && r[7].to == 26);
  CHECK(r[13].from == 86 && r[13].to == 104);
  CHECK(r[14].from == 104 && r[14].to == 165);
  CHECK_NEAR(r[14].factor, 0.88, 1e-6);
  CHECK(r[15].from == 165 && r[15].to == 215);
  CHECK_NEAR(r[15].factor, 0.70, 1e-6);
  CHECK_NEAR(r[7].factor, 1.0, 1e-6);
}

static void test_peaking_filter_magnitude() {
  EqFilter f{true, FilterType::Peaking, 1000.0f, 6.0f, 1.0f};
  CHECK_NEAR(filter_magnitude(f, 1000.0f, kRate), 1.995, 0.02);
  CHECK_NEAR(filter_magnitude(f, 100.0f, kRate), 1.0, 0.05);
}

static void test_low_shelf_magnitude() {
  EqFilter f{true, FilterType::LowShelf, 200.0f, 6.0f, 0.707f};
  CHECK_NEAR(filter_magnitude(f, 20.0f, kRate), 1.995, 0.02);
  CHECK_NEAR(filter_magnitude(f, 5000.0f, kRate), 1.0, 0.02);
}

static void test_high_shelf_magnitude() {
  EqFilter f{true, FilterType::HighShelf, 4000.0f, 6.0f, 0.707f};
  CHECK_NEAR(filter_magnitude(f, 10000.0f, kRate), 1.995, 0.05);
  CHECK_NEAR(filter_magnitude(f, 100.0f, kRate), 1.0, 0.02);
}

static void test_disabled_filters_give_flat_curve() {
  EqFilter f[kEqFilters] = {off(), off(), off(), off(), off()};
  f[2].gainDb = 9.0f;  // disabled, must have no effect
  float cal[kBands] = {};
  float curve[kBins];
  build_bin_curve(f, cal, kRate, curve);
  for (int i = 0; i < kBins; i++) CHECK_NEAR(curve[i], 1.0, 1e-6);
}

static void test_enabled_filter_shapes_curve() {
  EqFilter f[kEqFilters] = {off(), off(), off(), off(), off()};
  f[1] = EqFilter{true, FilterType::Peaking, 1033.6f, 6.0f, 1.0f};  // bin 24 centre
  float cal[kBands] = {};
  float curve[kBins];
  build_bin_curve(f, cal, kRate, curve);
  CHECK_NEAR(curve[24], 1.995, 0.02);
  CHECK_NEAR(curve[2], 1.0, 0.05);
}

static void test_calibration_gain_is_linear() {
  EqFilter f[kEqFilters] = {off(), off(), off(), off(), off()};
  float cal[kBands] = {};
  cal[5] = 6.0f;  // band 5 = bins 10..13; bin 10 is shared with band 4, bin 13 with band 6
  float curve[kBins];
  build_bin_curve(f, cal, kRate, curve);
  CHECK_NEAR(curve[11], std::pow(10.0, 6.0 / 20.0), 1e-3);
  CHECK_NEAR(curve[12], std::pow(10.0, 6.0 / 20.0), 1e-3);
  CHECK_NEAR(curve[10], std::pow(10.0, 3.0 / 20.0), 1e-3);  // mean of 0 dB and 6 dB
  CHECK_NEAR(curve[0], 1.0, 1e-6);                           // bin in no band
}

// Band energies with exactly the reference shape, scaled by `level`.
static void reference_energies(float level, float out[kBands]) {
  for (int b = 0; b < kBands; b++) out[b] = level * std::pow(10.0f, pink_reference_db()[b] / 20.0f);
}

// Band energies are bin means (WLED fftAddAvg); "too quiet" means a band's bin sum is below 1.
static void test_quiet_check_uses_band_sum() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  measured[14] = 0.5f;  // 62 bins: sum 31, enough signal
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::Ok);
  measured[14] = 0.01f;  // sum 0.62
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::TooQuiet);
}

static void test_noise_floor_check_names_the_band() {
  float measured[kBands], noise[kBands], out[kBands];
  reference_energies(500.0f, measured);
  for (int b = 0; b < kBands; b++) noise[b] = measured[b] / 10.0f;  // 20 dB below
  int band = -1;
  CHECK(compute_calibration(measured, 5000.0f, out, noise, &band) == CalResult::Ok);
  noise[14] = measured[14] / 2.0f;  // 6 dB below: less than kMinSnrDb
  CHECK(compute_calibration(measured, 5000.0f, out, noise, &band) == CalResult::BelowNoise);
  CHECK(band == 14);
}

static void test_calibration_of_ideal_pink_is_zero() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::Ok);
  for (int b = 0; b < kBands; b++) CHECK_NEAR(out[b], 0.0, 1e-3);
}

static void test_calibration_corrects_shape_difference() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  measured[5] *= 0.5f;  // 6.02 dB low
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::Ok);
  CHECK_NEAR(out[5], 6.0206 * 15.0 / 16.0, 0.01);
  CHECK_NEAR(out[0], -6.0206 / 16.0, 0.01);
}

static void test_calibration_clamps_to_12_db() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  measured[5] *= 0.01f;
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::Ok);
  CHECK_NEAR(out[5], 12.0, 1e-6);
}

static void test_calibration_refuses_silence() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  measured[3] = 0.2f;  // 3 bins: sum 0.6
  CHECK(compute_calibration(measured, 5000.0f, out) == CalResult::TooQuiet);
}

static void test_calibration_refuses_clipping() {
  float measured[kBands], out[kBands];
  reference_energies(500.0f, measured);
  CHECK(compute_calibration(measured, 32000.0f, out) == CalResult::Clipping);
}

TEST_MAIN(test_noise_floor_check_names_the_band(); test_quiet_check_uses_band_sum(); test_band_ranges_match_wled_22050_mapping(); test_peaking_filter_magnitude(); test_low_shelf_magnitude();
          test_high_shelf_magnitude(); test_disabled_filters_give_flat_curve(); test_enabled_filter_shapes_curve();
          test_calibration_gain_is_linear(); test_calibration_of_ideal_pink_is_zero();
          test_calibration_corrects_shape_difference();
          test_calibration_clamps_to_12_db(); test_calibration_refuses_silence(); test_calibration_refuses_clipping();)
