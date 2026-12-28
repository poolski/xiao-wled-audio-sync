#include "audio_input.h"

#include <Arduino.h>
#include <ESP_I2S.h>

#include "audio_dsp.h"

namespace {
I2SClass i2s;
int32_t raw[AudioDsp::kBlock];
}  // namespace

bool audio_input_begin() {
  i2s.setPins(D1, D0, -1, D2);
  return i2s.begin(I2S_MODE_STD, (uint32_t)AudioDsp::kSampleRate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO,
                   I2S_STD_SLOT_LEFT);
}

size_t audio_input_read(float* out, size_t n) {
  if (n > (size_t)AudioDsp::kBlock) n = AudioDsp::kBlock;
  size_t got = 0;
  while (got < n) {
    const size_t bytes = i2s.readBytes(reinterpret_cast<char*>(raw + got), (n - got) * sizeof(int32_t));
    if (bytes == 0) break;
    got += bytes / sizeof(int32_t);
  }
  for (size_t i = 0; i < got; i++) out[i] = raw[i] / 65536.0f;
  return got;
}
