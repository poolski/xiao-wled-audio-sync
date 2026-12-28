// XIAO ESP32-C5 + INMP441 -> WLED V2 audio sync sender.
#include <Arduino.h>
#include <mutex>

#include "audio_dsp.h"
#include "audio_input.h"
#include "net.h"
#include "settings.h"
#include "settings_store.h"
#include "sync_sender.h"
#include "web.h"

namespace {
constexpr uint32_t kSendIntervalMs = 22;  // WLED drops packets that arrive less than 20 ms apart

AudioDsp dsp;
Settings settings;
std::mutex settingsLock;  // settings is shared with the web server task
volatile uint32_t blocks = 0;
volatile uint32_t lastBlockUs = 0;

void audio_task(void*) {
  static float block[AudioDsp::kBlock];
  for (;;) {
    if (audio_input_read(block, AudioDsp::kBlock) != (size_t)AudioDsp::kBlock) continue;
    const uint32_t t0 = micros();
    dsp.process_block(block, AudioDsp::kBlock);
    lastBlockUs = micros() - t0;
    blocks = blocks + 1;
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  settings = load_settings();
  dsp.set_params(settings.audio);
  sync_sender_begin(settings.syncPort);
  sync_sender_set_unicast(settings.unicastTargets);
  if (!audio_input_begin()) Serial.println("i2s: begin failed");
  xTaskCreate(audio_task, "audio", 8192, nullptr, 5, nullptr);
  net_begin(settings, settingsLock);
  web_begin(settings, settingsLock);
}

void loop() {
  static uint32_t lastSend = 0, lastLog = 0;
  net_loop();
  if (web_take_wifi_change()) net_credentials_changed();

  const uint32_t now = millis();
  if (now - lastSend >= kSendIntervalMs) {
    lastSend = now;
    const AudioDsp::Output o = dsp.output();
    sync_sender_send(make_sync_packet(o.sampleRaw, o.sampleSmth, o.peak, o.bands, o.fftMagnitude, o.fftMajorPeak));
  }

  if (now - lastLog >= 5000) {
    lastLog = now;
    Serial.printf("stat: blocks %u, dsp %u us/block (budget 23220), sent %u, heap %u\n", (unsigned)blocks,
                  (unsigned)lastBlockUs, (unsigned)sync_sender_packets_sent(), (unsigned)ESP.getFreeHeap());
  }
  delay(1);
}
