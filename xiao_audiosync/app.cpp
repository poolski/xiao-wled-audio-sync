#include "app.h"

#include <Arduino.h>

#include <algorithm>
#include <atomic>

#include "audio_input.h"
#include "net.h"
#include "settings_store.h"
#include "sync_sender.h"
#include "web.h"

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
std::atomic<bool> calStartRequest{false};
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

// Applies settings to the DSP and the sender. Called from the main loop only.
void apply(const Settings& s, bool calibrating) {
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
    }
    app_settings_changed();
  }
  if (calStartRequest.exchange(false)) {
    {
      std::lock_guard<std::mutex> g(calLock);
      calibrator.start(now);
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

  float energy[kBands], cal[kBands];
  dsp.band_energy_averages(energy);
  const float peak = dsp.input_peak();
  bool ok;
  {
    std::lock_guard<std::mutex> g(calLock);
    ok = calibrator.finish(energy, peak, cal);
    Serial.printf("cal: %s (input peak %.0f)\n", calibrator.message(), peak);
  }
  if (ok) {
    std::lock_guard<std::mutex> g(settingsLock);
    std::copy(cal, cal + kBands, settings.bandCalDb);
  }
  app_settings_changed();  // restores the EQ curve, with the new correction if ok
}
}  // namespace

Settings& app_settings() { return settings; }
std::mutex& app_settings_lock() { return settingsLock; }

void app_settings_changed() { changed = true; }

void app_calibration_start() { calStartRequest = true; }
void app_calibration_reset() { calResetRequest = true; }

CalStatus app_calibration_status() {
  std::lock_guard<std::mutex> g(calLock);
  return CalStatus{calibrator.state(), calibrator.progress(millis()), calibrator.message()};
}

void app_begin() {
  settings = load_settings();
  apply(settings, false);
  if (!audio_input_begin()) Serial.println("i2s: begin failed");
  xTaskCreate(audio_task, "audio", 8192, nullptr, 5, nullptr);
  net_begin(settings, settingsLock);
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
  calibration_loop(now);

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
    sync_sender_send(
        make_sync_packet(last.sampleRaw, last.sampleSmth, last.peak, last.bands, last.fftMagnitude, last.fftMajorPeak));
  }

  if (now - lastLive >= kLiveIntervalMs) {
    lastLive = now;
    static LiveFrame f;  // 2 kB: keep it off the loop task stack
    f.out = last;
    f.out.peak = livePeak;
    livePeak = false;
    dsp.band_energies(f.energy);
    dsp.spectrum(f.spectrumRaw, f.spectrumCorrected);
    web_push_live(f);
  }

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
