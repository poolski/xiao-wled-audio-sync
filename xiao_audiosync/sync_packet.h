// WLED UDP sound sync "V2" packet (WLED 0.14+, header "00002").
// Layout must match struct audioSyncPacket in WLED usermods/audioreactive/audio_reactive.cpp,
// because WLED receivers accept only packets of exactly this size.
#pragma once
#include <cstdint>
#include <cstring>

struct __attribute__((packed)) AudioSyncPacket {
  char header[6];
  uint8_t reserved1[2];
  float sampleRaw;
  float sampleSmth;
  uint8_t samplePeak;
  uint8_t reserved2;
  uint8_t fftResult[16];
  uint16_t reserved3;
  float FFT_Magnitude;
  float FFT_MajorPeak;
};

static_assert(sizeof(AudioSyncPacket) == 44, "WLED V2 sync packet is 44 bytes");

inline AudioSyncPacket make_sync_packet(float sampleRaw, float sampleSmth, bool peak, const uint8_t bands[16],
                                        float fftMagnitude, float fftMajorPeak) {
  AudioSyncPacket p;
  std::memset(&p, 0, sizeof(p));
  std::memcpy(p.header, "00002", 6);
  p.sampleRaw = sampleRaw;
  p.sampleSmth = sampleSmth;
  p.samplePeak = peak ? 1 : 0;
  for (int i = 0; i < 16; i++) p.fftResult[i] = bands[i] > 254 ? 254 : bands[i];
  p.FFT_Magnitude = fftMagnitude;
  p.FFT_MajorPeak = fftMajorPeak;
  return p;
}
