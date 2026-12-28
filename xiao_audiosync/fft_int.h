// 16-bit fixed-point FFT for chips without an FPU (the ESP32-C5), as WLED uses on the ESP32-C3 and S2.
#pragma once
#include <cstdint>

constexpr int kFftIntMaxN = 512;

// In-place complex FFT of n interleaved values [re0, im0, re1, im1, ...]; n is a power of 2, at most
// kFftIntMaxN. Each of the log2(n) stages halves the values, so the result is the DFT divided by n
// (the same scaling as esp-dsp dsps_fft2r_sc16_ansi with dsps_bit_rev_sc16_ansi). Output is in natural order.
void fft_sc16(int16_t* data, int n);

// floor(sqrt(v))
uint32_t isqrt32(uint32_t v);
