#include <cstddef>
#include <cstring>

#include "check.h"
#include "sync_packet.h"

static const uint8_t kTestBands[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 100, 254, 255};

static void test_size_and_offsets() {
  CHECK(sizeof(AudioSyncPacket) == 44);
  CHECK(offsetof(AudioSyncPacket, header) == 0);
  CHECK(offsetof(AudioSyncPacket, sampleRaw) == 8);
  CHECK(offsetof(AudioSyncPacket, sampleSmth) == 12);
  CHECK(offsetof(AudioSyncPacket, samplePeak) == 16);
  CHECK(offsetof(AudioSyncPacket, fftResult) == 18);
  CHECK(offsetof(AudioSyncPacket, FFT_Magnitude) == 36);
  CHECK(offsetof(AudioSyncPacket, FFT_MajorPeak) == 40);
}

static void test_header_and_reserved_bytes() {
  AudioSyncPacket p = make_sync_packet(1.0f, 2.0f, true, kTestBands, 3.0f, 440.0f);
  const uint8_t* b = reinterpret_cast<const uint8_t*>(&p);
  CHECK(std::memcmp(b, "00002\0", 6) == 0);
  CHECK(b[6] == 0 && b[7] == 0);
  CHECK(b[17] == 0);
  CHECK(b[34] == 0 && b[35] == 0);
}

static void test_fields() {
  AudioSyncPacket p = make_sync_packet(1.0f, 2.5f, true, kTestBands, 3.0f, 440.0f);
  CHECK(p.samplePeak == 1);
  CHECK(p.fftResult[13] == 100);
  CHECK(p.fftResult[14] == 254);
  CHECK(p.fftResult[15] == 254);  // WLED clamps band values to 0..254
  AudioSyncPacket q = make_sync_packet(1.0f, 2.5f, false, kTestBands, 3.0f, 440.0f);
  CHECK(q.samplePeak == 0);
}

static void test_little_endian_float() {
  AudioSyncPacket p = make_sync_packet(1.0f, 0.0f, false, kTestBands, 0.0f, 0.0f);
  const uint8_t* b = reinterpret_cast<const uint8_t*>(&p);
  CHECK(b[8] == 0x00 && b[9] == 0x00 && b[10] == 0x80 && b[11] == 0x3f);
}

TEST_MAIN(test_size_and_offsets(); test_header_and_reserved_bytes(); test_fields();
          test_little_endian_float();)
