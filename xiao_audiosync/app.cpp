#include "app.h"

#include <Arduino.h>
#include <esp_ota_ops.h>

#include <algorithm>
#include <atomic>

#include "audio_input.h"
#include "mqtt.h"
#include "net.h"
#include "receivers.h"
#include "settings_store.h"
#include "sync_sender.h"
#include "web.h"

// The core marks a new OTA image valid at boot unless this returns true (esp32-hal-misc.c); this firmware
// marks it later, in mark_image_valid_when_healthy().
extern "C" bool verifyRollbackLater() { return true; }

namespace {
constexpr uint32_t kSendIntervalMs = 22;  // WLED drops packets that arrive less than 20 ms apart
constexpr uint32_t kLiveIntervalMs = 100;
constexpr uint32_t kSaveDelayMs = 2000;

AudioDsp dsp;
Settings settings;
std::mutex settingsLock;
std::atomic<bool> changed{false};
bool savePending = false;
uint32_t changedAtMs = 0;

std::mutex calLock;
Calibrator calibrator;
std::atomic<int> calStartRequest{0};  // 0: none, 1: pink, 2: silence
std::atomic<bool> calResetRequest{false};

volatile uint32_t blocks = 0;
volatile uint32_t lastBlockUs = 0;
// per stat window: block time sum and max, longest main loop gap
volatile uint32_t blockUsSum = 0, blockUsMax = 0, blockCountWin = 0;
uint32_t loopGapMaxUs = 0;

void audio_task(void*) {
  static float block[AudioDsp::kBlock];
  for (;;) {
    if (audio_input_read(block, AudioDsp::kBlock) != (size_t)AudioDsp::kBlock) continue;
    const uint32_t t0 = micros();
    dsp.process_block(block, AudioDsp::kBlock);
    lastBlockUs = micros() - t0;
    blockUsSum = blockUsSum + lastBlockUs;
    if (lastBlockUs > blockUsMax) blockUsMax = lastBlockUs;
    blockCountWin = blockCountWin + 1;
    blocks = blocks + 1;
  }
}

void set_flat_curve() {
  static float flat[kBins];
  std::fill(flat, flat + kBins, 1.0f);
  dsp.set_eq_curve(flat);
}

bool sendingOn = true;  // main loop only

// A new OTA image stays "pending verify" until app_loop marks it valid after kValidAfterMs of healthy
// running. A crash or power cut before that makes the bootloader start the previous image.
constexpr uint32_t kValidAfterMs = 60000;
bool imageMarked = false;

// force: a restart requested through the web UI; the image served that request, so it counts as healthy.
void mark_image_valid_when_healthy(uint32_t now, bool force = false) {
  if (imageMarked || (!force && now < kValidAfterMs) || blocks == 0) return;
  imageMarked = true;
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    Serial.println("ota: image marked valid");
  }
}

// Applies settings to the DSP and the sender. Called from the main loop only.
void apply(const Settings& s, bool calibrating) {
  sendingOn = s.sending;
  dsp.set_params(s.audio);
  dsp.set_bar_trim_db(s.barTrimDb);
  if (!calibrating) {
    static float curve[kBins];
    build_bin_curve(s.eq, s.bandCalDb, AudioDsp::kSampleRate, curve);
    dsp.set_eq_curve(curve);
  }
  sync_sender_begin(s.syncPort);
  sync_sender_set_unicast(s.unicastTargets);
}

Settings snapshot() {
  std::lock_guard<std::mutex> g(settingsLock);
  return settings;
}

bool calibrating() {
  std::lock_guard<std::mutex> g(calLock);
  return calibrator.state() == Calibrator::State::Running;
}

void calibration_loop(uint32_t now) {
  if (calResetRequest.exchange(false)) {
    {
      std::lock_guard<std::mutex> g(calLock);
      calibrator.cancel();
    }
    {
      std::lock_guard<std::mutex> g(settingsLock);
      std::fill(settings.bandCalDb, settings.bandCalDb + kBands, 0.0f);
      std::fill(settings.noiseFloor, settings.noiseFloor + kBands, 0.0f);
      settings.noiseLevel = 0;
    }
    app_settings_changed();
  }
  if (const int req = calStartRequest.exchange(0)) {
    {
      std::lock_guard<std::mutex> g(calLock);
      calibrator.start(now, req == 2 ? Calibrator::Mode::Silence : Calibrator::Mode::Pink);
    }
    set_flat_curve();
  }

  Calibrator::Step step;
  {
    std::lock_guard<std::mutex> g(calLock);
    step = calibrator.update(now);
  }
  if (step == Calibrator::Step::ResetAverages) dsp.reset_band_averages();
  if (step != Calibrator::Step::Finish) return;

  const float peak = dsp.input_peak();
  bool silence;
  {
    std::lock_guard<std::mutex> g(calLock);
    silence = calibrator.mode() == Calibrator::Mode::Silence;
  }
  if (silence) {
    float noise[kBands], level = 0;
    dsp.noise_measurements(noise, &level);
    bool ok;
    {
      std::lock_guard<std::mutex> g(calLock);
      ok = calibrator.finish_silence(peak);
      Serial.printf("cal: %s (level peak %.1f, input peak %.0f)\n", calibrator.message(), level, peak);
    }
    if (ok) {
      std::lock_guard<std::mutex> g(settingsLock);
      std::copy(noise, noise + kBands, settings.noiseFloor);
      settings.noiseLevel = level;
    }
  } else {
    float energy[kBands], cal[kBands], noise[kBands];
    dsp.band_energy_averages(energy);
    bool haveNoise;
    {
      std::lock_guard<std::mutex> g(settingsLock);
      std::copy(settings.noiseFloor, settings.noiseFloor + kBands, noise);
      haveNoise = std::any_of(noise, noise + kBands, [](float v) { return v > 0; });
    }
    bool ok;
    {
      std::lock_guard<std::mutex> g(calLock);
      ok = calibrator.finish(energy, peak, cal, haveNoise ? noise : nullptr);
      Serial.printf("cal: %s (input peak %.0f)\n", calibrator.message(), peak);
    }
    if (ok) {
      std::lock_guard<std::mutex> g(settingsLock);
      std::copy(cal, cal + kBands, settings.bandCalDb);
    }
  }
  app_settings_changed();  // restores the EQ curve, with the new correction if ok
}
}  // namespace

Settings& app_settings() { return settings; }
std::mutex& app_settings_lock() { return settingsLock; }

void app_settings_changed() { changed = true; }

void app_calibration_start(Calibrator::Mode mode) { calStartRequest = mode == Calibrator::Mode::Silence ? 2 : 1; }
void app_calibration_reset() { calResetRequest = true; }

CalStatus app_calibration_status() {
  std::lock_guard<std::mutex> g(calLock);
  return CalStatus{calibrator.state(), calibrator.mode(), calibrator.progress(millis()), calibrator.message()};
}

void app_begin() {
  settings = load_settings();
  apply(settings, false);
  if (!audio_input_begin()) Serial.println("i2s: begin failed");
  xTaskCreate(audio_task, "audio", 8192, nullptr, 5, nullptr);
  net_begin(settings, settingsLock);
  receivers_begin(settings, settingsLock);
  mqtt_begin();
  web_begin();
}

void app_loop() {
  static uint32_t lastSend = 0, lastLive = 0, lastLog = 0;
  static bool livePeak = false;
  static uint32_t lastLoopUs = 0, sentAtLog = 0;
  const uint32_t nowUs = micros();
  if (lastLoopUs && nowUs - lastLoopUs > loopGapMaxUs) loopGapMaxUs = nowUs - lastLoopUs;
  lastLoopUs = nowUs;
  static AudioDsp::Output last{};

  net_loop();
  if (web_take_wifi_change()) net_credentials_changed();

  const uint32_t now = millis();
  if (web_restart_due(now)) {
    mark_image_valid_when_healthy(now, true);
    Serial.println("app: restarting (requested by the web UI)");
    Serial.flush();
    ESP.restart();
  }
  calibration_loop(now);
  mark_image_valid_when_healthy(now);

  if (changed.exchange(false)) {
    apply(snapshot(), calibrating());
    savePending = true;
    changedAtMs = now;
  }
  if (savePending && now - changedAtMs >= kSaveDelayMs) {
    savePending = false;
    save_settings(snapshot());
  }

  if (now - lastSend >= kSendIntervalMs) {
    lastSend = now;
    last = dsp.output();
    livePeak = livePeak || last.peak;
    if (sendingOn)
      sync_sender_send(
          make_sync_packet(last.sampleRaw, last.sampleSmth, last.peak, last.bands, last.fftMagnitude, last.fftMajorPeak));
  }

  if (now - lastLive >= kLiveIntervalMs) {
    lastLive = now;
    static LiveFrame f;
    f.out = last;
    f.out.peak = livePeak;
    livePeak = false;
    dsp.band_energies(f.energy);
    web_push_live(f);
  }

  mqtt_loop(now, last.sampleSmth);

  if (now - lastLog >= 5000) {
    lastLog = now;
    const uint32_t sent = sync_sender_packets_sent(), n = blockCountWin ? blockCountWin : 1;
    Serial.printf("stat: blocks %u, dsp avg %u max %u us (budget 23220), loop gap max %u us, sent %u (+%u), heap %u\n",
                  (unsigned)blockCountWin, (unsigned)(blockUsSum / n), (unsigned)blockUsMax, (unsigned)loopGapMaxUs,
                  (unsigned)sent, (unsigned)(sent - sentAtLog), (unsigned)ESP.getFreeHeap());
    sentAtLog = sent;
    blockUsSum = 0;
    blockUsMax = 0;
    blockCountWin = 0;
    loopGapMaxUs = 0;
  }
}
