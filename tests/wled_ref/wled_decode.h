// Receive side of WLED's UDP sound sync, copied from WLED v16.0.1
// usermods/audioreactive/audio_reactive.cpp (struct audioSyncPacket, isValidUdpSyncVersion,
// receiveAudioData size check, decodeAudioData), reduced to plain C++ for host tests:
// the receiver's globals are fields of WledReceiver; PROGMEM/millis()/autoResetPeak removed.
//
// WLED is licensed under the EUPL-1.2. https://github.com/wled/WLED
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace wled_ref {

constexpr int NUM_GEQ_CHANNELS = 16;
constexpr const char* UDP_SYNC_HEADER = "00002";

// new "V2" audiosync struct - 44 Bytes
struct __attribute__((packed)) audioSyncPacket {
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

struct WledReceiver {
  float volumeSmth = 0, volumeRaw = 0;
  bool samplePeak = false;
  uint8_t fftResult[NUM_GEQ_CHANNELS] = {};
  float my_magnitude = 0, FFT_Magnitude = 0, FFT_MajorPeak = 1;

  static bool isValidUdpSyncVersion(const char* header) {
    return std::strncmp(header, UDP_SYNC_HEADER, 6) == 0;
  }

  void decodeAudioData(int packetSize, const uint8_t* fftBuff) {
    audioSyncPacket receivedPacket;
    std::memset(&receivedPacket, 0, sizeof(receivedPacket));
    std::memcpy(&receivedPacket, fftBuff, std::min((unsigned)packetSize, (unsigned)sizeof(receivedPacket)));
    volumeSmth = std::fmax(receivedPacket.sampleSmth, 0.0f);
    volumeRaw = std::fmax(receivedPacket.sampleRaw, 0.0f);
    if (!samplePeak) samplePeak = receivedPacket.samplePeak > 0;
    for (int i = 0; i < NUM_GEQ_CHANNELS; i++) fftResult[i] = receivedPacket.fftResult[i];
    my_magnitude = std::fmax(receivedPacket.FFT_Magnitude, 0.0f);
    FFT_Magnitude = my_magnitude;
    FFT_MajorPeak = std::clamp(receivedPacket.FFT_MajorPeak, 1.0f, 11025.0f);
  }

  // From receiveAudioData(): accept only V2 packets of exactly sizeof(audioSyncPacket).
  bool receive(const uint8_t* buf, size_t packetSize) {
    if (packetSize == sizeof(audioSyncPacket) && isValidUdpSyncVersion(reinterpret_cast<const char*>(buf))) {
      decodeAudioData((int)packetSize, buf);
      return true;
    }
    return false;
  }
};

}  // namespace wled_ref
