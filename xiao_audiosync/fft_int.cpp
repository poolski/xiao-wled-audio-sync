#include "fft_int.h"

#include <cmath>
#include <utility>

namespace {
struct Twiddles {
  int16_t re[kFftIntMaxN / 2];
  int16_t im[kFftIntMaxN / 2];
  Twiddles() {
    for (int j = 0; j < kFftIntMaxN / 2; j++) {
      const double a = -2.0 * 3.14159265358979323846 * j / kFftIntMaxN;
      re[j] = (int16_t)std::lround(32767.0 * std::cos(a));
      im[j] = (int16_t)std::lround(32767.0 * std::sin(a));
    }
  }
};

const Twiddles& twiddles() {
  static const Twiddles t;
  return t;
}
}  // namespace

void fft_sc16(int16_t* data, int n) {
  const Twiddles& w = twiddles();
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(data[2 * i], data[2 * j]);
      std::swap(data[2 * i + 1], data[2 * j + 1]);
    }
  }
  // Radix-2 decimation in time. The twiddle product is shifted by 16 instead of 15, and a by 1, so every
  // stage halves the values and they stay inside int16 (as the esp-dsp butterfly).
  for (int len = 2; len <= n; len <<= 1) {
    const int half = len / 2, stride = kFftIntMaxN / len;
    for (int i = 0; i < n; i += len) {
      for (int k = 0; k < half; k++) {
        int16_t* a = data + 2 * (i + k);
        int16_t* b = data + 2 * (i + k + half);
        const int32_t wr = w.re[k * stride], wi = w.im[k * stride];
        const int32_t tr = ((int32_t)b[0] * wr - (int32_t)b[1] * wi + 0x8000) >> 16;
        const int32_t ti = ((int32_t)b[0] * wi + (int32_t)b[1] * wr + 0x8000) >> 16;
        const int32_t ar = a[0] >> 1, ai = a[1] >> 1;
        a[0] = (int16_t)(ar + tr);
        a[1] = (int16_t)(ai + ti);
        b[0] = (int16_t)(ar - tr);
        b[1] = (int16_t)(ai - ti);
      }
    }
  }
}

uint32_t isqrt32(uint32_t v) {
  uint32_t root = 0, bit = 1u << 30;
  while (bit > v) bit >>= 2;
  while (bit) {
    if (v >= root + bit) {
      v -= root + bit;
      root = (root >> 1) + bit;
    } else {
      root >>= 1;
    }
    bit >>= 2;
  }
  return root;
}
