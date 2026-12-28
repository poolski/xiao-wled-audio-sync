#include "check.h"
#include "sync_packet.h"
#include "wled_decode.h"

static const uint8_t kTestBands[16] = {3, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 120, 140, 160, 200, 250};

static void test_wled_accepts_and_decodes_our_packet() {
  AudioSyncPacket p = make_sync_packet(12.5f, 7.25f, true, kTestBands, 1234.5f, 987.0f);
  wled_ref::WledReceiver rx;
  CHECK(rx.receive(reinterpret_cast<const uint8_t*>(&p), sizeof(p)));
  CHECK_NEAR(rx.volumeRaw, 12.5, 1e-6);
  CHECK_NEAR(rx.volumeSmth, 7.25, 1e-6);
  CHECK(rx.samplePeak);
  for (int i = 0; i < 16; i++) CHECK(rx.fftResult[i] == kTestBands[i]);
  CHECK_NEAR(rx.FFT_Magnitude, 1234.5, 1e-3);
  CHECK_NEAR(rx.FFT_MajorPeak, 987.0, 1e-3);
}

static void test_wled_rejects_truncated_packet() {
  AudioSyncPacket p = make_sync_packet(1, 1, false, kTestBands, 1, 100);
  wled_ref::WledReceiver rx;
  CHECK(!rx.receive(reinterpret_cast<const uint8_t*>(&p), sizeof(p) - 1));
}

TEST_MAIN(test_wled_accepts_and_decodes_our_packet(); test_wled_rejects_truncated_packet();)
