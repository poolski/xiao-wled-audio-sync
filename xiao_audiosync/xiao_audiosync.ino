// XIAO ESP32-C5 + INMP441 -> WLED V2 audio sync sender.
#include <Arduino.h>
#include <WiFi.h>

#include "audio_dsp.h"
#include "audio_input.h"
#include "settings.h"
#include "settings_store.h"
#include "sync_sender.h"

namespace {
constexpr uint32_t kSendIntervalMs = 22;  // WLED drops packets that arrive less than 20 ms apart

AudioDsp dsp;
Settings settings;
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

void wifi_connect() {
  if (settings.ssid.empty()) {
    Serial.println("wifi: no credentials; run tools/provision_serial.py");
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(settings.hostname.c_str());
  WiFi.setAutoReconnect(true);
  WiFi.begin(settings.ssid.c_str(), settings.password.c_str());
  Serial.printf("wifi: connecting to \"%s\"\n", settings.ssid.c_str());
}

// Serial provisioning, one line: "wifi\t<ssid>\t<password>\n".
void poll_serial() {
  static String line;
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c != '\n') {
      if (line.length() < 200) line += c;
      continue;
    }
    line.trim();
    const int t1 = line.indexOf('\t');
    const int t2 = t1 < 0 ? -1 : line.indexOf('\t', t1 + 1);
    if (line.startsWith("wifi") && t1 == 4 && t2 > t1) {
      settings.ssid = line.substring(t1 + 1, t2).c_str();
      settings.password = line.substring(t2 + 1).c_str();
      save_settings(settings);
      Serial.println("wifi: credentials saved");
      WiFi.disconnect();
      wifi_connect();
    }
    line = "";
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
  wifi_connect();
}

void loop() {
  static uint32_t lastSend = 0, lastLog = 0;
  static bool wasConnected = false;
  poll_serial();

  const uint32_t now = millis();
  if (now - lastSend >= kSendIntervalMs) {
    lastSend = now;
    const AudioDsp::Output o = dsp.output();
    sync_sender_send(make_sync_packet(o.sampleRaw, o.sampleSmth, o.peak, o.bands, o.fftMagnitude, o.fftMajorPeak));
  }

  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected != wasConnected) {
    wasConnected = connected;
    if (connected)
      Serial.printf("wifi: connected, ip %s, rssi %d, channel %d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI(),
                    WiFi.channel());
    else
      Serial.println("wifi: disconnected");
  }

  if (now - lastLog >= 5000) {
    lastLog = now;
    Serial.printf("stat: blocks %u, dsp %u us/block (budget 23220), sent %u, heap %u\n", (unsigned)blocks,
                  (unsigned)lastBlockUs, (unsigned)sync_sender_packets_sent(), (unsigned)ESP.getFreeHeap());
  }
  delay(1);
}
