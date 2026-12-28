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

static void test_calibration_gain_is_squared_for_sqrt_display() {
  EqFilter f[kEqFilters] = {off(), off(), off(), off(), off()};
  float cal[kBands] = {};
  cal[5] = 6.0f;  // band 5 = bins 10..13; bin 10 is shared with band 4, bin 13 with band 6
  float curve[kBins];
  build_bin_curve(f, cal, kRate, curve);
  CHECK_NEAR(curve[11], std::pow(10.0, 12.0 / 20.0), 1e-3);
  CHECK_NEAR(curve[12], std::pow(10.0, 12.0 / 20.0), 1e-3);
  CHECK_NEAR(curve[10], std::pow(10.0, 6.0 / 20.0), 1e-3);  // mean of 0 dB and 6 dB
  CHECK_NEAR(curve[0], 1.0, 1e-6);                           // bin in no band
}

static void test_calibration_targets_mean_level() {
  float measured[kBands];
  for (float& m : measured) m = 100.0f;
  measured[5] = 50.0f;
  float out[kBands];
  CHECK(compute_calibration(measured, out) == CalResult::Ok);
  CHECK_NEAR(out[5], 5.644, 0.01);
  CHECK_NEAR(out[0], -0.376, 0.01);
}

static void test_calibration_clamps_to_12_db() {
  float measured[kBands];
  for (float& m : measured) m = 100.0f;
  measured[5] = 1.0f;
  float out[kBands];
  CHECK(compute_calibration(measured, out) == CalResult::Ok);
  CHECK_NEAR(out[5], 12.0, 1e-6);
}

static void test_calibration_refuses_silence() {
  float measured[kBands];
  for (float& m : measured) m = 100.0f;
  measured[3] = 0.5f;
  float out[kBands];
  CHECK(compute_calibration(measured, out) == CalResult::TooQuiet);
}

static void test_calibration_refuses_clipping() {
  float measured[kBands];
  for (float& m : measured) m = 100.0f;
  measured[9] = 254.0f;
  float out[kBands];
  CHECK(compute_calibration(measured, out) == CalResult::Clipping);
}

TEST_MAIN(test_band_ranges_match_wled_22050_mapping(); test_peaking_filter_magnitude(); test_low_shelf_magnitude();
          test_high_shelf_magnitude(); test_disabled_filters_give_flat_curve(); test_enabled_filter_shapes_curve();
          test_calibration_gain_is_squared_for_sqrt_display(); test_calibration_targets_mean_level();
          test_calibration_clamps_to_12_db(); test_calibration_refuses_silence(); test_calibration_refuses_clipping();)
