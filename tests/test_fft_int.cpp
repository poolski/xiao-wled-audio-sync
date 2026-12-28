#include <cmath>
#include <cstdlib>
#include <vector>

#include "check.h"
#include "fft_int.h"

static constexpr double kPi = 3.14159265358979323846;

static void test_isqrt32_is_floor_sqrt() {
  CHECK(isqrt32(0) == 0);
  CHECK(isqrt32(1) == 1);
  CHECK(isqrt32(3) == 1);
  CHECK(isqrt32(4) == 2);
  CHECK(isqrt32(99) == 9);
  CHECK(isqrt32(100) == 10);
  CHECK(isqrt32(2147395600u) == 46340);  // 46340^2
  CHECK(isqrt32(0xFFFFFFFFu) == 65535);
  for (uint32_t v = 1; v < 200000; v += 37) {
    const uint32_t r = isqrt32(v);
    CHECK(r * r <= v && (uint64_t)(r + 1) * (r + 1) > v);
  }
}

static double mag(const int16_t* d, int k) { return std::hypot((double)d[2 * k], (double)d[2 * k + 1]); }

static void test_sine_gives_half_amplitude_in_its_bin() {
  const int n = 512;
  std::vector<int16_t> d(2 * n);
  for (int i = 0; i < n; i++) {
    d[2 * i] = (int16_t)std::lround(16000.0 * std::cos(2 * kPi * 23 * i / n));
    d[2 * i + 1] = 0;
  }
  fft_sc16(d.data(), n);
  CHECK_NEAR(mag(d.data(), 23), 8000.0, 80.0);  // DFT = A*n/2, divided by n
  CHECK_NEAR(mag(d.data(), n - 23), 8000.0, 80.0);
  for (int k = 0; k < n; k++)
    if (k != 23 && k != n - 23) CHECK(mag(d.data(), k) < 8.0);
}

static void test_matches_float_dft_divided_by_n() {
  const int n = 512;
  std::vector<int16_t> d(2 * n);
  std::vector<double> x(n);
  std::srand(5);
  for (int i = 0; i < n; i++) {
    x[i] = (std::rand() % 20001) - 10000;
    d[2 * i] = (int16_t)x[i];
    d[2 * i + 1] = 0;
  }
  fft_sc16(d.data(), n);
  double worst = 0;
  for (int k = 0; k < n / 2; k++) {
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) {
      re += x[i] * std::cos(2 * kPi * k * i / n);
      im -= x[i] * std::sin(2 * kPi * k * i / n);
    }
    worst = std::fmax(worst, std::fabs(re / n - d[2 * k]));
    worst = std::fmax(worst, std::fabs(im / n - d[2 * k + 1]));
  }
  CHECK(worst <= 6.0);  // rounding of 9 stages
}

static void test_full_scale_input_does_not_overflow() {
  const int n = 512;
  std::vector<int16_t> d(2 * n);
  for (int i = 0; i < n; i++) {
    d[2 * i] = (i & 1) ? -32768 : 32767;  // all energy in bin n/2
    d[2 * i + 1] = 0;
  }
  fft_sc16(d.data(), n);
  CHECK_NEAR(mag(d.data(), n / 2), 32767.0, 40.0);
  CHECK(mag(d.data(), 0) < 4.0);
}

static void test_smaller_power_of_two() {
  const int n = 16;
  std::vector<int16_t> d(2 * n);
  for (int i = 0; i < n; i++) {
    d[2 * i] = (int16_t)std::lround(8000.0 * std::sin(2 * kPi * 3 * i / n));
    d[2 * i + 1] = 0;
  }
  fft_sc16(d.data(), n);
  CHECK_NEAR(mag(d.data(), 3), 4000.0, 20.0);
  CHECK(mag(d.data(), 5) < 4.0);
}

TEST_MAIN(test_isqrt32_is_floor_sqrt(); test_sine_gives_half_amplitude_in_its_bin(); test_matches_float_dft_divided_by_n();
          test_full_scale_input_does_not_overflow(); test_smaller_power_of_two();)
