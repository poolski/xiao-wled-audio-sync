#include "calibrator.h"

#include <algorithm>
#include <cstdio>

void Calibrator::start(uint32_t nowMs, Mode mode) {
  state_ = State::Running;
  mode_ = mode;
  averaging_ = false;
  startMs_ = nowMs;
  std::snprintf(message_, sizeof(message_), "Measuring");
}

void Calibrator::cancel() {
  state_ = State::Idle;
  message_[0] = '\0';
}

Calibrator::Step Calibrator::update(uint32_t nowMs) {
  if (state_ != State::Running) return Step::None;
  const uint32_t t = nowMs - startMs_;
  if (!averaging_ && t >= kSettleMs) {
    averaging_ = true;
    return Step::ResetAverages;
  }
  if (averaging_ && t >= kSettleMs + measure_ms()) {
    state_ = State::Idle;  // finish() or finish_silence() sets Done or Error
    return Step::Finish;
  }
  return Step::None;
}

bool Calibrator::finish(const float bandEnergy[kBands], float inputPeak, float outCalDb[kBands],
                        const float* noiseFloor) {
  int band = -1;
  switch (compute_calibration(bandEnergy, inputPeak, outCalDb, noiseFloor, &band)) {
    case CalResult::Ok:
      state_ = State::Done;
      std::snprintf(message_, sizeof(message_), "Calibrated");
      return true;
    case CalResult::TooQuiet:
      state_ = State::Error;
      std::snprintf(message_, sizeof(message_), "Too quiet: play the pink noise louder or move the speaker closer");
      return false;
    case CalResult::BelowNoise:
      state_ = State::Error;
      std::snprintf(message_, sizeof(message_),
                    "Too quiet in band %d: less than %.0f dB above the room noise; play the pink noise louder", band,
                    (double)kMinSnrDb);
      return false;
    case CalResult::Clipping:
    default:
      state_ = State::Error;
      std::snprintf(message_, sizeof(message_), "Too loud: the microphone clipped; turn the pink noise down");
      return false;
  }
}

bool Calibrator::finish_silence(float inputPeak) {
  if (inputPeak >= 32000.0f) {
    state_ = State::Error;
    std::snprintf(message_, sizeof(message_), "Too loud: the microphone clipped; the room must be quiet");
    return false;
  }
  state_ = State::Done;
  std::snprintf(message_, sizeof(message_), "Noise floor measured");
  return true;
}

float Calibrator::progress(uint32_t nowMs) const {
  if (state_ != State::Running) return state_ == State::Done ? 1.0f : 0.0f;
  return std::clamp((float)(nowMs - startMs_) / (float)(kSettleMs + measure_ms()), 0.0f, 1.0f);
}
