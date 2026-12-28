// INMP441 on I2S: SCK=D1 (GPIO0), WS=D0 (GPIO1), SD=D2 (GPIO25), L/R to GND (left slot).
#pragma once
#include <cstddef>

bool audio_input_begin();

// Blocks until n samples are read. Samples are the 32-bit I2S value / 65536 (as WLED's I2SSource).
// Returns the number of samples read (less than n only on an I2S error).
size_t audio_input_read(float* out, size_t n);
